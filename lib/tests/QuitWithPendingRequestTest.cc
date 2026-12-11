// Regression test for https://github.com/drogonframework/drogon/issues/1657
// app().quit() must not deadlock while a request handler is blocked in the
// synchronous sendRequest() of a client that runs on the main loop.
#include <drogon/drogon.h>
#include <trantor/net/EventLoopThread.h>
#include <trantor/net/TcpServer.h>
#include <iostream>
#include <memory>

using namespace drogon;

int main()
{
    // A peer that reads the request, never answers, and asks the application
    // to quit while the request is pending.
    trantor::EventLoopThread peerThread("SilentPeer");
    peerThread.run();
    trantor::TcpServer peer(peerThread.getLoop(),
                            trantor::InetAddress("127.0.0.1", 0),
                            "SilentPeer");
    peer.setRecvMessageCallback(
        [](const trantor::TcpConnectionPtr &, trantor::MsgBuffer *msg) {
            msg->retrieveAll();
            app().quit();
        });
    peer.start();
    const auto peerPort = peer.address().toPort();

    auto result = ReqResult::Ok;
    app().registerHandler(
        "/",
        [peerPort,
         &result](const HttpRequestPtr &,
                  std::function<void(const HttpResponsePtr &)> &&callback) {
            auto client = HttpClient::newHttpClient("127.0.0.1", peerPort);
            result =
                client->sendRequest(HttpRequest::newHttpRequest(), 1.0).first;
            callback(HttpResponse::newHttpResponse());
        });

    HttpClientPtr trigger;
    app().registerBeginningAdvice([&trigger]() {
        // The listeners are started right after this advice, by posting
        // listen() to the IO loop. Post behind it before connecting.
        app().getLoop()->queueInLoop([&trigger]() {
            app().getIOLoop(0)->queueInLoop([&trigger]() {
                trigger = HttpClient::newHttpClient(
                    "127.0.0.1", app().getListeners().front().toPort());
                trigger->sendRequest(HttpRequest::newHttpRequest(),
                                     [](ReqResult, const HttpResponsePtr &) {});
            });
        });
    });
    app().setThreadNum(1).addListener("127.0.0.1", 0).run();
    peer.stop();

    if (result != ReqResult::Timeout)
    {
        std::cerr << "unexpected result: " << result << std::endl;
        return 1;
    }
    return 0;
}

// Regression test for https://github.com/drogonframework/drogon/issues/1657
#include <drogon/drogon.h>
#include <trantor/net/EventLoopThread.h>
#include <trantor/net/TcpServer.h>
#include <array>
#include <atomic>
#include <chrono>
#include <cstdlib>
#include <future>
#include <iostream>
#include <optional>

using namespace drogon;
using namespace std::chrono_literals;

namespace
{
[[noreturn]] void fail(const std::string &message)
{
    std::cerr << message << std::endl;
    std::_Exit(EXIT_FAILURE);
}

HttpRequestPtr request(std::string path)
{
    auto req = HttpRequest::newHttpRequest();
    req->setPath(std::move(path));
    return req;
}

void sendOnReadyConnection(const HttpClientPtr &client,
                           const std::string &path,
                           HttpReqCallback callback,
                           double timeout = 0)
{
    client->getLoop()->assertInLoopThread();
    const auto sent = client->bytesSent();
    client->sendRequest(request(path), std::move(callback), timeout);
    if (client->bytesSent() == sent)
        fail(path + " could not send on the ready connection");
}

void waitForListener(trantor::EventLoop *loop,
                     uint16_t port,
                     std::chrono::steady_clock::time_point deadline,
                     std::function<void(const HttpClientPtr &, size_t)> ready,
                     std::optional<size_t> expectedLoop = std::nullopt)
{
    auto client = HttpClient::newHttpClient("127.0.0.1", port, false, loop);
    client->sendRequest(
        request("/ready"),
        [client, loop, port, deadline, ready = std::move(ready), expectedLoop](
            ReqResult result, const HttpResponsePtr &response) mutable {
            if (result == ReqResult::Ok && response->statusCode() == k200OK)
            {
                const auto body = response->body();
                if (body != "0" && body != "1")
                    fail("readiness request used an unexpected I/O loop");
                const size_t index = (body == "0") ? 0 : 1;
                if (!expectedLoop || index == *expectedLoop)
                {
                    ready(client, index);
                    return;
                }
            }

            if (std::chrono::steady_clock::now() >= deadline)
                fail("listener did not become ready");
            loop->runAfter(0.01,
                           [loop,
                            port,
                            deadline,
                            ready = std::move(ready),
                            expectedLoop]() mutable {
                               waitForListener(loop,
                                               port,
                                               deadline,
                                               std::move(ready),
                                               expectedLoop);
                           });
        },
        0.25);
}
}  // namespace

int main()
{
    std::array<HttpClientPtr, 2> clients;
    std::atomic_bool lateSent{false};
    std::atomic_bool lateEntered{false};
    std::atomic_bool disconnectFinished{false};
    std::promise<void> pendingResponse;
    auto finished = pendingResponse.get_future();

    trantor::EventLoopThread peerThread("SilentPeer");
    peerThread.run();
    auto *peerLoop = peerThread.getLoop();
    trantor::TcpServer peer(peerLoop,
                            trantor::InetAddress("127.0.0.1", 0),
                            "SilentPeer");

    bool shutdownStarted = false;
    peer.setRecvMessageCallback(
        [&](const trantor::TcpConnectionPtr &, trantor::MsgBuffer *msg) {
            msg->retrieveAll();
            if (shutdownStarted)
                return;
            shutdownStarted = true;
            app().quit();
            app().getLoop()->queueInLoop([&]() {
                // On the old shutdown path, this runs behind loop 0's
                // acknowledgment while loop 1 is still in sendRequest().
                app().getIOLoop(0)->queueInLoop([&]() {
                    peerLoop->queueInLoop([&]() {
                        sendOnReadyConnection(
                            clients[0],
                            "/late",
                            [](ReqResult result, const HttpResponsePtr &) {
                                if (result == ReqResult::Ok)
                                    fail("late request got a response");
                            });
                        lateSent = true;
                    });
                });
            });
        });
    peer.start();

    auto synchronousRequest = [port = peer.address().toPort()](double timeout) {
        auto client = HttpClient::newHttpClient("127.0.0.1",
                                                port,
                                                false,
                                                app().getLoop());
        return client->sendRequest(HttpRequest::newHttpRequest(), timeout)
            .first;
    };

    app().registerHandler(
        "/ready",
        [](const HttpRequestPtr &,
           std::function<void(const HttpResponsePtr &)> &&callback) {
            auto response = HttpResponse::newHttpResponse();
            response->setBody(std::to_string(app().getCurrentThreadIndex()));
            callback(response);
        });
    app().registerHandler(
        "/pending",
        [&](const HttpRequestPtr &,
            std::function<void(const HttpResponsePtr &)> &&callback) {
            if (app().getCurrentThreadIndex() != 1)
                fail("pending request used the wrong I/O loop");
            if (synchronousRequest(2.0) != ReqResult::Timeout)
                fail("synchronous request did not time out");
            app().getLoop()->runAfter(0.1, [callback = std::move(callback)]() {
                callback(HttpResponse::newHttpResponse());
            });
        });
    app().registerHandler(
        "/late",
        [&](const HttpRequestPtr &,
            std::function<void(const HttpResponsePtr &)> &&callback) {
            lateEntered = true;
            synchronousRequest(6.0);
            callback(HttpResponse::newHttpResponse());
        });

    app().setConnectionCallback([&](const trantor::TcpConnectionPtr &conn) {
        if (conn->disconnected() && !app().isRunning())
        {
            if (synchronousRequest(0.1) != ReqResult::Timeout)
                fail("disconnect callback could not use the main loop");
            // The main loop keeps running while the listeners are closed.
            std::promise<void> listed;
            app().getLoop()->queueInLoop([&listed]() {
                app().getListeners();
                listed.set_value();
            });
            listed.get_future().wait();
            disconnectFinished = true;
        }
    });

    app().registerBeginningAdvice([&]() {
        const auto listeners = app().getListeners();
        const auto secondPort = listeners.back().toPort();
        const auto deadline = std::chrono::steady_clock::now() + 2s;
        auto sendTrigger = [&pendingResponse](const HttpClientPtr &client) {
            sendOnReadyConnection(
                client,
                "/pending",
                [&pendingResponse](ReqResult result,
                                   const HttpResponsePtr &response) {
                    if (result != ReqResult::Ok)
                        fail("trigger request failed: " +
                             drogon::to_string(result));
                    if (response->statusCode() != k200OK)
                        fail("pending request did not complete");
                    pendingResponse.set_value();
                },
                8.0);
        };
        waitForListener(
            peerLoop,
            listeners.front().toPort(),
            deadline,
            [&, secondPort, deadline, sendTrigger](const HttpClientPtr &first,
                                                   size_t i) {
                clients[i] = first;
                waitForListener(
                    peerLoop,
                    secondPort,
                    deadline,
                    [&, sendTrigger](const HttpClientPtr &second, size_t j) {
                        clients[j] = second;
                        sendTrigger(clients[1]);
                    },
                    1 - i);
            });
        peerLoop->runAfter(7.0, [&]() {
            fail(lateEntered ? "late keep-alive handler stalled shutdown"
                             : "shutdown did not complete");
        });
    });

    app()
        .setThreadNum(2)
        .setIdleConnectionTimeout(0)
        .addListener("127.0.0.1", 0)
        .run();
    if (!lateSent)
        fail("late keep-alive request was never sent");
    if (lateEntered)
        fail("late keep-alive handler was admitted during shutdown");
    if (finished.wait_for(1s) != std::future_status::ready)
        fail("pending response was lost during shutdown");
    if (!disconnectFinished)
        fail("disconnect callback did not finish");
    peer.stop();
    peerLoop->queueInLoop([&]() {
        clients = {};
        peerLoop->quit();
    });
    peerThread.wait();
}

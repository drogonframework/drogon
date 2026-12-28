// Regression test for https://github.com/drogonframework/drogon/issues/2664
#include <drogon/drogon.h>
#include <atomic>
#include <cstdlib>
#include <iostream>
#include <memory>

using namespace drogon;

static std::atomic_bool sessionValueCreated{false};
static std::atomic_bool sessionValueDestroyed{false};

struct SessionValue
{
    SessionValue()
    {
        sessionValueCreated = true;
    }

    ~SessionValue()
    {
        sessionValueDestroyed = true;
    }
};

static void createSession(const HttpClientPtr &client, int retries)
{
    client->sendRequest(
        HttpRequest::newHttpRequest(),
        [client, retries](ReqResult result, const HttpResponsePtr &) {
            if (result == ReqResult::Ok || retries == 0)
            {
                app().quit();
                return;
            }
            // The listener may not be ready yet.
            app().getLoop()->runAfter(0.05, [client, retries]() {
                createSession(client, retries - 1);
            });
        });
}

int main()
{
    app().registerHandler(
        "/",
        [](const HttpRequestPtr &req,
           std::function<void(const HttpResponsePtr &)> &&callback) {
            req->session()->insert("value", std::make_shared<SessionValue>());
            callback(HttpResponse::newHttpResponse());
        });
    app().registerBeginningAdvice([]() {
        const auto port = app().getListeners().front().toPort();
        auto *loop = app().getLoop();
        createSession(HttpClient::newHttpClient("127.0.0.1", port, false, loop),
                      40);
    });
    app().enableSession(1200).addListener("127.0.0.1", 0).run();

    if (!sessionValueCreated)
    {
        std::cerr << "the session was not created" << std::endl;
        return EXIT_FAILURE;
    }
    if (!sessionValueDestroyed)
    {
        std::cerr << "the session is still alive after run()" << std::endl;
        return EXIT_FAILURE;
    }
    return EXIT_SUCCESS;
}

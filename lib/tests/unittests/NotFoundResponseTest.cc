#include <drogon/HttpAppFramework.h>
#include <drogon/HttpResponse.h>
#include <drogon/drogon_test.h>

#include <future>
#include <utility>

using namespace drogon;

// The default 404 page is cached per IO thread, but each caller must get a
// response of its own. Otherwise a cookie or header added to one 404, for
// example by a pre-sending advice, is sent to every later client as well.
DROGON_TEST(NotFoundResponseIsNotShared)
{
    std::promise<std::pair<HttpResponsePtr, HttpResponsePtr>> promise;
    auto future = promise.get_future();
    // The IO loops exist once the main loop is running.
    app().getLoop()->queueInLoop([&promise]() {
        app().getIOLoop(0)->queueInLoop([&promise]() {
            auto first = HttpResponse::newNotFoundResponse();
            first->addCookie("user", "first");
            first->addHeader("x-user", "first");
            promise.set_value({first, HttpResponse::newNotFoundResponse()});
        });
    });

    const auto responses = future.get();
    REQUIRE(responses.first != nullptr);
    REQUIRE(responses.second != nullptr);
    CHECK(responses.first != responses.second);
    CHECK(responses.second->statusCode() == k404NotFound);
    CHECK(responses.second->body() == responses.first->body());
    CHECK(responses.second->cookies().empty());
    CHECK(responses.second->getHeader("x-user").empty());
}

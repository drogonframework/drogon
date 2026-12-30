#include <drogon/HttpClient.h>
#include <drogon/drogon_test.h>

#include <string>

using namespace drogon;

// A partial response carries the same configured headers as the whole file.
DROGON_TEST(StaticFileRangeHeadersTest)
{
    auto client = HttpClient::newHttpClient("127.0.0.1", 8848);
    for (const std::string range : {"", "bytes=0-9"})
    {
        const auto status = range.empty() ? k200OK : k206PartialContent;

        auto req = HttpRequest::newHttpRequest();
        req->setPath("/range-test.txt");
        if (!range.empty())
        {
            req->addHeader("range", range);
        }
        client->sendRequest(
            req,
            [req, status, TEST_CTX](ReqResult result,
                                    const HttpResponsePtr &resp) {
                REQUIRE(result == ReqResult::Ok);
                CHECK(resp->getStatusCode() == status);
                CHECK(resp->getHeader("cross-origin-resource-policy") ==
                      "cross-origin");
                CHECK(resp->getHeader("vary") == "Accept-Encoding");
                CHECK(resp->contentType() == CT_TEXT_PLAIN);
            });

        // The location's default type is for files of an unknown type.
        req = HttpRequest::newHttpRequest();
        req->setPath("/certs/server.crt");
        if (!range.empty())
        {
            req->addHeader("range", range);
        }
        client->sendRequest(req,
                            [req, status, TEST_CTX](
                                ReqResult result, const HttpResponsePtr &resp) {
                                REQUIRE(result == ReqResult::Ok);
                                CHECK(resp->getStatusCode() == status);
                                CHECK(resp->getHeader("content-type") ==
                                      "application/x-x509-ca-cert");
                            });
    }
}

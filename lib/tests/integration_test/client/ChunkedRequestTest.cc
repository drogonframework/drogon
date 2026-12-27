#include <drogon/HttpClient.h>
#include <drogon/drogon_test.h>
#include <trantor/net/TcpClient.h>

#include <future>
#include <string>
#include <string_view>

using namespace drogon;

namespace
{
std::string sendChunkedRequest(trantor::EventLoop *loop,
                               const std::string &request)
{
    auto client = std::make_shared<trantor::TcpClient>(
        loop, trantor::InetAddress{"127.0.0.1", 8848}, "chunked-request-test");
    auto response = std::make_shared<std::string>();
    std::promise<void> disconnected;

    client->setMessageCallback([response](const trantor::TcpConnectionPtr &,
                                          trantor::MsgBuffer *buffer) {
        response->append(buffer->read(buffer->readableBytes()));
    });
    client->setConnectionCallback(
        [&request, &disconnected](const trantor::TcpConnectionPtr &connection) {
            if (connection->connected())
            {
                connection->send(request);
                connection->shutdown();
            }
            else
            {
                disconnected.set_value();
            }
        });

    client->connect();
    disconnected.get_future().wait();
    return *response;
}

size_t countOk(const std::string &response)
{
    constexpr std::string_view ok{"HTTP/1.1 200 OK\r\n"};
    size_t count = 0;
    for (auto pos = response.find(ok); pos != std::string::npos;
         pos = response.find(ok, pos + ok.size()))
    {
        ++count;
    }
    return count;
}

std::string chunkedPut(const std::string &coding, const std::string &trailers)
{
    return "PUT /api/v1/apitest/static HTTP/1.1\r\n"
           "Host: localhost\r\n"
           "Transfer-Encoding: " +
           coding +
           "\r\n\r\n"
           "1\r\nx\r\n0\r\n" +
           trailers + "\r\n";
}

// Sent after a chunked request to check that all of it has been consumed.
const std::string nextRequest =
    "PUT /api/v1/apitest/static HTTP/1.1\r\n"
    "Host: localhost\r\n"
    "Content-Length: 0\r\n"
    "Connection: close\r\n\r\n";
}  // namespace

DROGON_TEST(ChunkedRequestWithTrailers)
{
    auto client = HttpClient::newHttpClient("127.0.0.1", 8848);
    const auto response = sendChunkedRequest(
        client->getLoop(),
        chunkedPut("chunked", "X-Checksum: abc\r\nX-Empty:\r\n") + nextRequest);

    CHECK(countOk(response) == 2);
}

DROGON_TEST(ChunkedCodingIsCaseInsensitive)
{
    auto client = HttpClient::newHttpClient("127.0.0.1", 8848);
    const auto response =
        sendChunkedRequest(client->getLoop(),
                           chunkedPut("Chunked", "") + nextRequest);

    CHECK(countOk(response) == 2);
}

DROGON_TEST(RejectMalformedTrailer)
{
    auto client = HttpClient::newHttpClient("127.0.0.1", 8848);
    for (const std::string trailer : {"no-colon\r\n",
                                      ": no-name\r\n",
                                      "X-Name : value\r\n",
                                      " folded: value\r\n",
                                      "X-Bare: a\nb\r\n"})
    {
        const auto response =
            sendChunkedRequest(client->getLoop(),
                               chunkedPut("chunked", trailer));

        CHECK(response.rfind("HTTP/1.1 400 Bad Request\r\n", 0) == 0);
    }
}

DROGON_TEST(RejectOversizedTrailers)
{
    auto client = HttpClient::newHttpClient("127.0.0.1", 8848);
    std::string trailers;
    for (int i = 0; i < 80; ++i)
    {
        trailers += "X-Padding: " + std::string(1024, 'a') + "\r\n";
    }
    const auto response =
        sendChunkedRequest(client->getLoop(), chunkedPut("chunked", trailers));

    CHECK(response.rfind("HTTP/1.1 400 Bad Request\r\n", 0) == 0);
}

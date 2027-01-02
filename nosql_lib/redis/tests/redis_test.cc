#define DROGON_TEST_MAIN
#include <drogon/nosql/RedisClient.h>
#include <drogon/drogon_test.h>
#include <drogon/drogon.h>
#include <trantor/net/EventLoopThread.h>
#include <trantor/net/TcpServer.h>
#include <functional>
#include <future>
#include <iostream>
#include <memory>
#include <string>
#include <thread>
#include <vector>

using namespace std::chrono_literals;
using namespace drogon::nosql;

RedisClientPtr redisClient;

DROGON_TEST(RedisTest)
{
    redisClient = drogon::nosql::RedisClient::newRedisClient(
        trantor::InetAddress("127.0.0.1", 6379), 1);
    REQUIRE(redisClient != nullptr);
    // std::this_thread::sleep_for(1s);
    redisClient->newTransactionAsync(
        [TEST_CTX](const RedisTransactionPtr &transPtr) {
            // 1
            transPtr->execCommandAsync(
                [TEST_CTX](const drogon::nosql::RedisResult &r) { SUCCESS(); },
                [TEST_CTX](const std::exception &err) { MANDATE(err.what()); },
                "ping");
            // 2
            transPtr->execute(
                [TEST_CTX](const drogon::nosql::RedisResult &r) { SUCCESS(); },
                [TEST_CTX](const std::exception &err) { MANDATE(err.what()); });
        });
    // 3
    redisClient->execCommandAsync(
        [TEST_CTX](const drogon::nosql::RedisResult &r) { SUCCESS(); },
        [TEST_CTX](const std::exception &err) { MANDATE(err.what()); },
        "set %s %s",
        "id_123",
        "drogon");
    // 4
    redisClient->execCommandAsync(
        [TEST_CTX](const drogon::nosql::RedisResult &r) {
            MANDATE(r.type() == RedisResultType::kArray);
            MANDATE(r.asArray().size() == 1UL);
        },
        [TEST_CTX](const std::exception &err) { MANDATE(err.what()); },
        "keys id_*");
    // 5
    redisClient->execCommandAsync(
        [TEST_CTX](const drogon::nosql::RedisResult &r) {
            MANDATE(r.asString() == "hello");
        },
        [TEST_CTX](const RedisException &err) { MANDATE(err.what()); },
        "echo %s",
        "hello");
    // 6
    redisClient->execCommandAsync(
        [TEST_CTX](const drogon::nosql::RedisResult &r) { SUCCESS(); },
        [TEST_CTX](const RedisException &err) { MANDATE(err.what()); },
        "flushall");
    // 7
    redisClient->execCommandAsync(

        [TEST_CTX](const drogon::nosql::RedisResult &r) {
            MANDATE(r.type() == RedisResultType::kNil);
        },
        [TEST_CTX](const RedisException &err) { MANDATE(err.what()); },
        "get %s",
        "xxxxx");

#ifdef __cpp_impl_coroutine
    auto coro_test = [TEST_CTX]() -> drogon::Task<> {
        // 8
        try
        {
            auto r = co_await redisClient->execCommandCoro("get %s", "haha");
            MANDATE(r.type() == RedisResultType::kNil);
        }
        catch (const RedisException &err)
        {
            FAULT(err.what());
        }
    };
    drogon::sync_wait(coro_test());
#endif

    // 9. Test sync
    try
    {
        auto res = redisClient->execCommandSync<std::string>(
            [](const RedisResult &result) { return result.asString(); },
            "set %s %s",
            "sync_key",
            "sync_value");
        MANDATE(res == "OK");
    }
    catch (const RedisException &err)
    {
        MANDATE(err.what());
    }

    try
    {
        auto [isNull, str] =
            redisClient->execCommandSync<std::pair<bool, std::string>>(
                [](const RedisResult &result) -> std::pair<bool, std::string> {
                    if (result.isNil())
                    {
                        return {true, ""};
                    }
                    return {false, result.asString()};
                },
                "get %s",
                "sync_key");
        MANDATE(isNull == false);
        MANDATE(str == "sync_value");
    }
    catch (const RedisException &err)
    {
        MANDATE(err.what());
    }

    // 10. Test sync redis exception
    try
    {
        auto [isNull, str] =
            redisClient->execCommandSync<std::pair<bool, std::string>>(
                [](const RedisResult &result) -> std::pair<bool, std::string> {
                    if (result.isNil())
                    {
                        return {true, ""};
                    }
                    return {false, result.asString()};
                },
                "get %s %s",
                "sync_key",
                "sync_key");
        MANDATE(false);
    }
    catch (const RedisException &err)
    {
        LOG_INFO << "Successfully catch sync error: " << err.what();
        MANDATE(err.code() == RedisErrorCode::kRedisError);
        SUCCESS();
    }

    // 11. Test sync process function exception
    try
    {
        auto value = redisClient->execCommandSync<std::string>(
            [](const RedisResult &result) {
                if (result.isNil())
                {
                    throw std::runtime_error("Key not exists");
                }
                return result.asString();
            },
            "get %s",
            "not_exists");
        MANDATE(false);
    }
    catch (const RedisException &err)
    {
        (void)err;
        MANDATE(false);
    }
    catch (const std::runtime_error &err)
    {
        MANDATE(std::string("Key not exists") == err.what());
        SUCCESS();
    }

    // 12. Test omit template parameter
    try
    {
        auto i = redisClient->execCommandSync(
            [](const RedisResult &r) { return r.asInteger(); },
            "del %s",
            "sync_key");
        MANDATE(i == 1);
    }
    catch (const RedisException &err)
    {
        MANDATE(err.what());
    }
}

namespace
{
// Sends firstReply to the first command and closes its connection, then answers
// nil to each command.
class BreakingServer
{
  public:
    explicit BreakingServer(const std::string &firstReply = "")
    {
        thread_.run();
        server_ = std::make_unique<trantor::TcpServer>(
            thread_.getLoop(),
            trantor::InetAddress("127.0.0.1", 0),
            "BreakingServer");
        server_->setRecvMessageCallback(
            [this, firstReply](const trantor::TcpConnectionPtr &conn,
                               trantor::MsgBuffer *buffer) {
                buffer->retrieveAll();
                if (!broken_)
                {
                    broken_ = true;
                    if (firstReply.empty())
                    {
                        conn->forceClose();
                        return;
                    }
                    conn->send(firstReply);
                    conn->shutdown();
                    return;
                }
                conn->send("$-1\r\n");
            });
        server_->setConnectionCallback(
            [this](const trantor::TcpConnectionPtr &conn) {
                if (conn->disconnected() && !lost_)
                {
                    lost_ = true;
                    lostPromise_.set_value();
                }
            });
        server_->start();
    }

    ~BreakingServer()
    {
        server_->stop();
    }

    // Waits until the client closes its side of the first connection.
    bool waitForDisconnection()
    {
        return lostPromise_.get_future().wait_for(10s) ==
               std::future_status::ready;
    }

    RedisClientPtr newClient() const
    {
        return RedisClient::newRedisClient(server_->address(), 1);
    }

  private:
    trantor::EventLoopThread thread_;
    std::unique_ptr<trantor::TcpServer> server_;
    bool broken_{false};
    bool lost_{false};
    std::promise<void> lostPromise_;
};

// Sends the command again from the exception callback, at most 20 times.
// Gives the number of errors before the reply.
struct Retry : public std::enable_shared_from_this<Retry>
{
    explicit Retry(RedisClientPtr redis) : client(std::move(redis))
    {
    }

    void send()
    {
        client->execCommandAsync(
            [self = shared_from_this()](const RedisResult &) {
                self->done.set_value(self->errors);
            },
            [self = shared_from_this()](const RedisException &) {
                if (++self->errors == 20)
                    self->done.set_value(self->errors);
                else
                    self->send();
            },
            "get key");
    }

    RedisClientPtr client;
    int errors{0};
    std::promise<int> done;
};
}  // namespace

DROGON_TEST(RedisCommandArgv)
{
    const auto toString = [](const RedisResult &r) { return r.asString(); };
    const auto toInteger = [](const RedisResult &r) { return r.asInteger(); };
    const std::string binary("a %s\r\n\0%", 9);
    for (const double timeout : {-1.0, 5.0})
    {
        auto client = RedisClient::newRedisClient(
            trantor::InetAddress("127.0.0.1", 6379));
        client->setTimeout(timeout);
        // The client is not connected yet
        CHECK_THROWS_AS(client->execCommandArgvSync(toString, {}),
                        RedisException);
        CHECK_THROWS_AS(client->execCommandSync(toString, "get %"),
                        RedisException);
        CHECK(client->execCommandArgvSync(toString, {"echo", binary}) ==
              binary);

        std::vector<std::string> keys;
        for (int i = 0; i < 1000; ++i)
            keys.push_back("argv " + std::to_string(i));
        std::vector<std::string_view> mset{"mset"};
        std::vector<std::string_view> del{"del"};
        for (const auto &key : keys)
        {
            mset.insert(mset.end(), {key, binary});
            del.push_back(key);
        }
        CHECK(client->execCommandArgvSync(toString, mset) == "OK");
        CHECK(client->execCommandArgvSync(toInteger, del) == 1000);

#ifdef __cpp_impl_coroutine
        auto echo = [client, binary]() -> drogon::Task<std::string> {
            auto result =
                co_await client->execCommandArgvCoro({"echo", binary});
            co_return result.asString();
        };
        CHECK(drogon::sync_wait(echo()) == binary);
#endif

        auto transaction = client->newTransaction();
        CHECK(transaction->execCommandArgvSync(toString, {"echo", binary}) ==
              "QUEUED");
        std::promise<std::string> executed;
        transaction->execute(
            [&executed](const RedisResult &r) {
                executed.set_value(r.asArray().at(0).asString());
            },
            [&executed](const RedisException &err) {
                executed.set_value(err.what());
            });
        CHECK(executed.get_future().get() == binary);

        // An invalid command cancels the transaction
        transaction.reset();
        transaction = client->newTransaction();
        CHECK_THROWS_AS(transaction->execCommandArgvSync(toString, {}),
                        RedisException);
        CHECK_THROWS_AS(transaction->execCommandArgvSync(toString, {"ping"}),
                        RedisException);
    }
}

DROGON_TEST(RedisRetryAfterDisconnect)
{
    BreakingServer server;
    auto retry = std::make_shared<Retry>(server.newClient());
    auto errors = retry->done.get_future();
    retry->send();
    // The client connects again after 2 seconds.
    REQUIRE(errors.wait_for(10s) == std::future_status::ready);
    CHECK(errors.get() == 1);
}

DROGON_TEST(RedisReleaseTransactionAfterDisconnect)
{
    BreakingServer server;
    auto client = server.newClient();
    std::promise<void> broken;
    std::shared_ptr<RedisTransaction> transaction;
    client->newTransactionAsync([&](const RedisTransactionPtr &trans) {
        transaction = trans;
        trans->execCommandAsync([](const RedisResult &) {},
                                [&broken](const RedisException &) {
                                    broken.set_value();
                                },
                                "get key");
    });
    REQUIRE(broken.get_future().wait_for(10s) == std::future_status::ready);
    // The transaction must not give the lost connection back to the client.
    std::this_thread::sleep_for(100ms);
    transaction.reset();

    auto retry = std::make_shared<Retry>(client);
    auto errors = retry->done.get_future();
    retry->send();
    REQUIRE(errors.wait_for(10s) == std::future_status::ready);
    CHECK(errors.get() == 0);
}

DROGON_TEST(RedisReleaseIdleTransactionAfterDisconnect)
{
    BreakingServer server("+OK\r\n");
    auto client = server.newClient();
    std::promise<RedisTransactionPtr> begun;
    client->newTransactionAsync(
        [&begun](const RedisTransactionPtr &trans) { begun.set_value(trans); });
    auto transaction = begun.get_future().get();
    REQUIRE(server.waitForDisconnection());

    // The reply comes from the new connection. At that time only the
    // transaction owns the lost one. Keep the event loop busy, so that DISCARD
    // stays in its queue until the transaction is destroyed.
    std::promise<void> busy;
    std::promise<void> released;
    client->execCommandAsync(
        [&](const RedisResult &) {
            busy.set_value();
            released.get_future().wait();
        },
        [](const RedisException &) {},
        "get key");
    REQUIRE(busy.get_future().wait_for(10s) == std::future_status::ready);
    transaction.reset();
    released.set_value();

    auto retry = std::make_shared<Retry>(client);
    auto errors = retry->done.get_future();
    retry->send();
    REQUIRE(errors.wait_for(10s) == std::future_status::ready);
    CHECK(errors.get() == 0);
}

DROGON_TEST(RedisCloseWhileConnecting)
{
    BreakingServer server;
    // The delays close the clients at different steps of the connection.
    std::vector<RedisClientPtr> clients;
    for (int i = 0; i < 100; ++i)
    {
        clients.push_back(server.newClient());
        std::this_thread::sleep_for(std::chrono::microseconds(i * 4));
        clients.back()->closeAll();
    }
    std::this_thread::sleep_for(100ms);
    clients.clear();
    SUCCESS();
}

int main(int argc, char **argv)
{
#ifndef USE_REDIS
    LOG_DEBUG << "Drogon is built without Redis. No tests executed.";
    return 0;
#endif
    std::promise<void> p1;
    std::future<void> f1 = p1.get_future();

    std::thread thr([&]() {
        p1.set_value();
        drogon::app().run();
    });

    f1.get();
    int testStatus = drogon::test::run(argc, argv);
    drogon::app().getLoop()->queueInLoop([]() { drogon::app().quit(); });
    thr.join();
    return testStatus;
}

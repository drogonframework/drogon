/**
 *
 *  @file transaction_connection_leak_test.cc
 *
 *  Copyright 2026, Sebastian Ricaldoni - Celteeka Software.
 *  All rights reserved.
 *  Use of this source code is governed by a MIT license
 *  that can be found in the License file.
 *
 *  Drogon
 *
 *  Regression test for a leaked PostgreSQL connection after a transaction
 *  commits while the client is being closed.
 *
 */

#define DROGON_TEST_MAIN
#include <drogon/config.h>
#include <drogon/drogon_test.h>
#include <drogon/orm/DbClient.h>
#include <trantor/utils/Logger.h>

#include <chrono>
#include <condition_variable>
#include <cstdlib>
#include <future>
#include <memory>
#include <mutex>
#include <string>
#include <thread>

#if USE_POSTGRESQL
#include "DbConnection.h"
// Test-only white-box access to the connection pool, so the test can observe
// the connection's destruction in both Debug and Release builds.
// Standard/trantor includes precede #define so only DbClientImpl.h sees it.
#define private public
#include "DbClientImpl.h"
#undef private

using namespace drogon;
using namespace drogon::orm;
using namespace std::chrono_literals;

namespace
{
bool waitForConnectionDestruction(const std::weak_ptr<DbConnection> &weakConn,
                                  std::chrono::milliseconds timeout)
{
    const auto deadline = std::chrono::steady_clock::now() + timeout;
    while (!weakConn.expired())
    {
        if (std::chrono::steady_clock::now() >= deadline)
        {
            return false;
        }
        std::this_thread::yield();
    }
    return true;
}
}  // namespace

DROGON_TEST(TransactionConnectionLeakAfterCloseAll)
{
    std::string connInfo =
        "host=127.0.0.1 port=5432 dbname=postgres user=postgres "
        "password=12345 client_encoding=utf8";
    if (const char *envConnInfo = std::getenv("DROGON_TEST_DB_CONN_INFO"))
    {
        connInfo = envConnInfo;
    }

    auto client = DbClient::newPgClient(connInfo, 1, false);
    REQUIRE(client != nullptr);

    const auto readyDeadline = std::chrono::steady_clock::now() + 10s;
    while (!client->hasAvailableConnections() &&
           std::chrono::steady_clock::now() < readyDeadline)
    {
        std::this_thread::yield();
    }
    REQUIRE(client->hasAvailableConnections());

    std::weak_ptr<DbConnection> weakConn;
    {
        auto impl = std::static_pointer_cast<DbClientImpl>(client);
        std::lock_guard<std::mutex> lock(impl->connectionsMutex_);
        REQUIRE(!impl->connections_.empty());
        weakConn = *impl->connections_.begin();
    }
    REQUIRE(!weakConn.expired());

    auto commitDone = std::make_shared<std::promise<bool>>();
    auto commitFuture = commitDone->get_future();
    auto closeDone = std::make_shared<std::promise<void>>();
    auto closeFuture = closeDone->get_future();

    enum class CloseRequest
    {
        Pending,
        Start,
        Cancel
    };
    std::mutex closerMutex;
    std::condition_variable closerCv;
    CloseRequest closeRequest{CloseRequest::Pending};

    std::thread closer(
        [client, closeDone, &closerMutex, &closerCv, &closeRequest]() {
            {
                std::unique_lock<std::mutex> lock(closerMutex);
                closerCv.wait(lock, [&closeRequest]() {
                    return closeRequest != CloseRequest::Pending;
                });
                if (closeRequest == CloseRequest::Cancel)
                {
                    return;
                }
            }
            client->closeAll();
            closeDone->set_value();
        });

    auto trans = client->newTransaction(
        [client, commitDone, &closerMutex, &closerCv, &closeRequest](
            bool committed) {
            bool startClose = false;
            {
                std::lock_guard<std::mutex> lock(closerMutex);
                if (closeRequest == CloseRequest::Pending)
                {
                    closeRequest = CloseRequest::Start;
                    startClose = true;
                }
            }
            if (startClose)
            {
                closerCv.notify_one();
                // Wait until closeAll() has swapped the connection out of the
                // pool, then let the committed result finish its idle callback.
                const auto deadline = std::chrono::steady_clock::now() + 10s;
                while (client->hasAvailableConnections() &&
                       std::chrono::steady_clock::now() < deadline)
                {
                    std::this_thread::yield();
                }
            }
            commitDone->set_value(committed);
        });
    REQUIRE(trans != nullptr);
    trans->execSqlSync("select 1");
    trans.reset();

    const bool commitFinished =
        commitFuture.wait_for(10s) == std::future_status::ready;
    bool committed = false;
    bool closeFinished = false;
    if (commitFinished)
    {
        committed = commitFuture.get();
        closeFinished = closeFuture.wait_for(10s) == std::future_status::ready;
        if (closeFinished)
        {
            closeFuture.get();
        }
        closer.join();
    }
    else
    {
        {
            std::lock_guard<std::mutex> lock(closerMutex);
            if (closeRequest == CloseRequest::Pending)
            {
                closeRequest = CloseRequest::Cancel;
            }
        }
        closerCv.notify_all();
        closer.join();
    }
    CHECK(commitFinished);
    CHECK(committed);
    CHECK(closeFinished);

    if (commitFinished && closeFinished)
    {
        // In the fixed code the connection is destroyed as soon as closeAll()
        // finishes. The timeout only bounds the failure case where the
        // connection leaks.
        CHECK(waitForConnectionDestruction(weakConn, 2s));
    }
    client.reset();
}
#endif

int main(int argc, char **argv)
{
    trantor::Logger::setLogLevel(trantor::Logger::LogLevel::kTrace);
#if USE_POSTGRESQL
    return test::run(argc, argv);
#else
    LOG_DEBUG << "Drogon is built without Postgresql. No tests executed.";
    return 0;
#endif
}

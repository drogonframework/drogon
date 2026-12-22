/**
 *
 *  @file DbClientImpl.cc
 *  @author An Tao
 *
 *  Copyright 2018, An Tao.  All rights reserved.
 *  https://github.com/an-tao/drogon
 *  Use of this source code is governed by a MIT license
 *  that can be found in the License file.
 *
 *  Drogon
 *
 */

#include "DbClientImpl.h"
#include "DbConnection.h"
#include "../../lib/src/TaskTimeoutFlag.h"
#include <drogon/config.h>
#include <string_view>
#if USE_POSTGRESQL
#include "postgresql_impl/PgConnection.h"
#endif
#if USE_MYSQL
#include "mysql_impl/MysqlConnection.h"
#endif
#if USE_SQLITE3
#include "sqlite3_impl/Sqlite3Connection.h"
#endif
#include "TransactionImpl.h"
#include <drogon/drogon.h>
#include <drogon/orm/DbClient.h>
#include <drogon/orm/Exception.h>
#include <iostream>
#include <memory>
#include <sstream>
#include <stdio.h>
#ifndef _WIN32
#include <sys/select.h>
#include <unistd.h>
#endif
#include <thread>
#include <trantor/net/EventLoop.h>
#include <trantor/net/Channel.h>
#include <unordered_set>
#include <vector>

using namespace drogon;
using namespace drogon::orm;

DbClientImpl::DbClientImpl(
    const std::string &connInfo,
    size_t connNum,
#if LIBPQ_SUPPORTS_BATCH_MODE
    ClientType type,
    bool autoBatch,
    const std::vector<std::string> &initializationQueries)
#else
    ClientType type,
    const std::vector<std::string> &initializationQueries)
#endif
    : numberOfConnections_(connNum),
      initializationQueries_(initializationQueries),
#if LIBPQ_SUPPORTS_BATCH_MODE
      autoBatch_(autoBatch),
#endif
      loops_(type == ClientType::Sqlite3
                 ? 1
                 : (connNum < std::thread::hardware_concurrency()
                        ? connNum
                        : std::thread::hardware_concurrency()),
             "DbLoop")
{
    type_ = type;
    connectionInfo_ = connInfo;
    LOG_TRACE << "type=" << (int)type;
    assert(connNum > 0);
}

void DbClientImpl::init()
{
    // LOG_DEBUG << loops_.getLoopNum();
    loops_.start();
    if (type_ == ClientType::PostgreSQL || type_ == ClientType::Mysql)
    {
        for (size_t i = 0; i < numberOfConnections_; ++i)
        {
            auto loop = loops_.getNextLoop();
            std::weak_ptr<DbClientImpl> weakThis = shared_from_this();
            loop->runInLoop([weakThis, loop]() {
                if (auto thisPtr = weakThis.lock())
                {
                    thisPtr->newConnection(loop);
                }
            });
        }
    }
    else if (type_ == ClientType::Sqlite3)
    {
        sharedMutexPtr_ = std::make_shared<SharedMutex>();
        assert(sharedMutexPtr_);

        for (size_t i = 0; i < numberOfConnections_; ++i)
        {
            newConnection(nullptr);
        }
    }
}

DbClientImpl::~DbClientImpl() noexcept
{
    closeAll();
}

void DbClientImpl::closeAll()
{
    // Everything is swapped out while the pool state is stable and destroyed
    // afterwards: destroying a connection runs user callbacks, and those can
    // hold the last reference to this client. Closing it with the mutex still
    // held re-enters closeAll() and deadlocks.
    decltype(connections_) connections;
    decltype(readyConnections_) readyConnections;
    decltype(busyConnections_) busyConnections;
    {
        std::lock_guard<std::mutex> lock(connectionsMutex_);
        closed_ = true;
        connections.swap(connections_);
        readyConnections.swap(readyConnections_);
        busyConnections.swap(busyConnections_);
    }
    for (auto const &conn : connections)
    {
        conn->disconnect();
    }
}

void DbClientImpl::execSql(
    const char *sql,
    size_t sqlLength,
    size_t paraNum,
    std::vector<const char *> &&parameters,
    std::vector<int> &&length,
    std::vector<int> &&format,
    ResultCallback &&rcb,
    std::function<void(const std::exception_ptr &)> &&exceptCallback)
{
    assert(paraNum == parameters.size());
    assert(paraNum == length.size());
    assert(paraNum == format.size());
    assert(rcb);
    if (timeout_ > 0.0)
    {
        execSqlWithTimeout(sql,
                           sqlLength,
                           paraNum,
                           std::move(parameters),
                           std::move(length),
                           std::move(format),
                           std::move(rcb),
                           std::move(exceptCallback));
        return;
    }
    DbConnectionPtr conn;
    bool busy = false;
    bool unavailable = false;
    {
        std::lock_guard<std::mutex> guard(connectionsMutex_);

        if (failedSqliteConnections_ == numberOfConnections_)
        {
            unavailable = true;
        }
        else if (readyConnections_.size() == 0)
        {
            if (sqlCmdBuffer_.size() > 200000)
            {
                // too many queries in buffer;
                busy = true;
            }
            else
            {
                // LOG_TRACE << "Push query to buffer";
                std::shared_ptr<SqlCmd> cmd =
                    std::make_shared<SqlCmd>(std::string_view{sql, sqlLength},
                                             paraNum,
                                             std::move(parameters),
                                             std::move(length),
                                             std::move(format),
                                             std::move(rcb),
                                             std::move(exceptCallback));
                sqlCmdBuffer_.push_back(std::move(cmd));
            }
        }
        else
        {
            auto iter = readyConnections_.begin();
            busyConnections_.insert(*iter);
            conn = *iter;
            readyConnections_.erase(iter);
        }
    }
    if (conn)
    {
        conn->execSql({sql, sqlLength},
                      paraNum,
                      std::move(parameters),
                      std::move(length),
                      std::move(format),
                      std::move(rcb),
                      std::move(exceptCallback));
        return;
    }
    if (unavailable)
    {
        exceptCallback(std::make_exception_ptr(
            BrokenConnection("No usable SQLite connections remain")));
        return;
    }
    if (busy)
    {
        auto exceptPtr =
            std::make_exception_ptr(Failure("Too many queries in buffer"));
        exceptCallback(exceptPtr);
        return;
    }
}

void DbClientImpl::newTransactionAsync(
    const std::function<void(const std::shared_ptr<Transaction> &)> &callback,
    TransactionType transType)
{
    DbConnectionPtr conn;
    bool unavailable = false;
    {
        std::lock_guard<std::mutex> lock(connectionsMutex_);
        if (failedSqliteConnections_ == numberOfConnections_)
        {
            unavailable = true;
        }
        else if (!readyConnections_.empty())
        {
            auto iter = readyConnections_.begin();
            busyConnections_.insert(*iter);
            conn = *iter;
            readyConnections_.erase(iter);
        }
        else
        {
            auto callbackPtr = std::make_shared<
                std::function<void(const std::shared_ptr<Transaction> &)>>(
                callback);
            if (timeout_ > 0.0)
            {
                auto newCallbackPtr =
                    std::make_shared<std::weak_ptr<std::function<void(
                        const std::shared_ptr<Transaction> &)>>>();
                std::weak_ptr<DbClientImpl> weakThis = shared_from_this();
                auto timeoutFlagPtr = std::make_shared<TaskTimeoutFlag>(
                    loops_.getNextLoop(),
                    std::chrono::duration<double>(timeout_),
                    [newCallbackPtr, callbackPtr, weakThis]() {
                        auto cbPtr = (*newCallbackPtr).lock();
                        // The client may already be gone when the timer fires;
                        // only touch the callback list while it is alive.
                        auto thisPtr = weakThis.lock();
                        if (cbPtr && thisPtr)
                        {
                            std::lock_guard<std::mutex> lock(
                                thisPtr->connectionsMutex_);
                            for (auto iter = thisPtr->transCallbacks_.begin();
                                 iter != thisPtr->transCallbacks_.end();
                                 ++iter)
                            {
                                if (cbPtr == iter->first)
                                {
                                    thisPtr->transCallbacks_.erase(iter);
                                    break;
                                }
                            }
                        }
                        (*callbackPtr)(nullptr);
                    });
                callbackPtr = std::make_shared<
                    std::function<void(const std::shared_ptr<Transaction> &)>>(
                    [callbackPtr, timeoutFlagPtr](
                        const std::shared_ptr<Transaction> &trans) {
                        if (timeoutFlagPtr->done())
                            return;
                        (*callbackPtr)(trans);
                    });
                (*newCallbackPtr) = callbackPtr;
                timeoutFlagPtr->runTimer();
            }
            transCallbacks_.push_back({callbackPtr, transType});
        }
    }
    if (unavailable)
    {
        callback(nullptr);
        return;
    }
    if (conn)
    {
        makeTrans(conn,
                  std::function<void(const std::shared_ptr<Transaction> &)>(
                      callback),
                  transType);
    }
}

void DbClientImpl::makeTrans(
    const DbConnectionPtr &conn,
    std::function<void(const std::shared_ptr<Transaction> &)> &&callback,
    TransactionType transType)
{
    std::weak_ptr<DbClientImpl> weakThis = shared_from_this();
    auto trans = std::make_shared<TransactionImpl>(
        type_,
        conn,
        std::function<void(bool)>(),
        [weakThis, weakConn = std::weak_ptr<DbConnection>(conn)]() {
            // The callback is stored as the connection's idle callback, so a
            // strong capture would form a cycle that leaks the connection when
            // closeAll() runs before the cycle is broken.
            auto thisPtr = weakThis.lock();
            if (!thisPtr)
                return;
            auto connPtr = weakConn.lock();
            if (!connPtr)
                return;
            if (connPtr->status() == ConnectStatus::Bad)
            {
                return;
            }
            {
                std::lock_guard<std::mutex> guard(thisPtr->connectionsMutex_);
                if (thisPtr->connections_.find(connPtr) ==
                    thisPtr->connections_.end())
                {
                    // connection is broken and removed
                    assert(thisPtr->busyConnections_.find(connPtr) ==
                               thisPtr->busyConnections_.end() &&
                           thisPtr->readyConnections_.find(connPtr) ==
                               thisPtr->readyConnections_.end());

                    return;
                }
            }
            connPtr->loop()->queueInLoop([weakThis, connPtr]() {
                auto thisPtr = weakThis.lock();
                if (!thisPtr)
                    return;
                std::weak_ptr<DbConnection> weakIdleConn = connPtr;
                connPtr->setIdleCallback([weakThis, weakIdleConn]() {
                    auto thisPtr = weakThis.lock();
                    if (!thisPtr)
                        return;
                    auto idleConnPtr = weakIdleConn.lock();
                    if (!idleConnPtr)
                        return;
                    thisPtr->handleNewTask(idleConnPtr);
                });
                thisPtr->handleNewTask(connPtr);
            });
        },
        transType);
    trans->doBegin();
    if (timeout_ > 0.0)
    {
        trans->setTimeout(timeout_);
    }
    conn->loop()->queueInLoop(
        [callback = std::move(callback), trans]() { callback(trans); });
}

std::shared_ptr<Transaction> DbClientImpl::newTransaction(
    const std::function<void(bool)> &commitCallback,
    TransactionType transType) noexcept(false)
{
    std::promise<std::shared_ptr<Transaction>> pro;
    auto f = pro.get_future();
    newTransactionAsync(
        [&pro](const std::shared_ptr<Transaction> &trans) {
            pro.set_value(trans);
        },
        transType);
    auto trans = f.get();
    if (!trans)
    {
        // Sample the pool state in a short critical section and leave it before
        // throwing. With the throw inside the lock, sqlite3_failed_commit
        // aborted 10/10 on Windows with BUILD_SHARED_LIBS=ON: the exception
        // unwound through a teardown that re-entered closeAll() and locked this
        // mutex again, which MSVC reports as resource_deadlock_would_occur from
        // a noexcept destructor. Throwing after the unlock makes the same test
        // pass 20/20.
        bool noUsableConnection = false;
        {
            std::lock_guard<std::mutex> lock(connectionsMutex_);
            noUsableConnection =
                (failedSqliteConnections_ == numberOfConnections_);
        }
        if (noUsableConnection)
            throw BrokenConnection("No usable SQLite connections remain");
        throw TimeoutError("Timeout, no connection available for transaction");
    }
    trans->setCommitCallback(commitCallback);
    return trans;
}

void DbClientImpl::handleNewTask(const DbConnectionPtr &connPtr)
{
    std::function<void(const std::shared_ptr<Transaction> &)> transCallback;
    TransactionType transType{TransactionType::Deferred};
    std::shared_ptr<SqlCmd> cmd;
    {
        std::lock_guard<std::mutex> guard(connectionsMutex_);
        if (!transCallbacks_.empty())
        {
            auto &entry = transCallbacks_.front();
            transCallback = std::move(*entry.first);
            transType = entry.second;
            transCallbacks_.pop_front();
        }
        else if (!sqlCmdBuffer_.empty())
        {
            cmd = std::move(sqlCmdBuffer_.front());
            sqlCmdBuffer_.pop_front();
        }
        else
        {
            // Connection is idle, put it into the readyConnections_ set;
            busyConnections_.erase(connPtr);
            readyConnections_.insert(connPtr);
        }
    }
    if (transCallback)
    {
        makeTrans(connPtr, std::move(transCallback), transType);
        return;
    }
    if (cmd)
    {
        connPtr->execSql(std::move(cmd->sql_),
                         cmd->parametersNumber_,
                         std::move(cmd->parameters_),
                         std::move(cmd->lengths_),
                         std::move(cmd->formats_),
                         std::move(cmd->callback_),
                         std::move(cmd->exceptionCallback_));
        return;
    }
}

DbConnectionPtr DbClientImpl::newConnection(trantor::EventLoop *loop)
{
    DbConnectionPtr connPtr;
    if (type_ == ClientType::PostgreSQL)
    {
#if USE_POSTGRESQL
#if LIBPQ_SUPPORTS_BATCH_MODE
        connPtr =
            std::make_shared<PgConnection>(loop, connectionInfo_, autoBatch_);
#else
        connPtr = std::make_shared<PgConnection>(loop, connectionInfo_, false);
#endif
#else
        return nullptr;
#endif
    }
    else if (type_ == ClientType::Mysql)
    {
#if USE_MYSQL
        connPtr = std::make_shared<MysqlConnection>(loop, connectionInfo_);
#else
        return nullptr;
#endif
    }
    else if (type_ == ClientType::Sqlite3)
    {
#if USE_SQLITE3
        connPtr = std::make_shared<Sqlite3Connection>(loop,
                                                      connectionInfo_,
                                                      sharedMutexPtr_,
                                                      initializationQueries_);
#else
        return nullptr;
#endif
    }
    else
    {
        return nullptr;
        (void)(loop);
    }
    std::weak_ptr<DbClientImpl> weakPtr = shared_from_this();
    connPtr->setCloseCallback([weakPtr](const DbConnectionPtr &closeConnPtr) {
        // Erase the connection
        auto thisPtr = weakPtr.lock();
        if (!thisPtr)
            return;
        if (thisPtr->type_ == ClientType::Sqlite3)
        {
            decltype(sqlCmdBuffer_) commands;
            decltype(transCallbacks_) transactions;
            {
                std::lock_guard<std::mutex> guard(thisPtr->connectionsMutex_);
                if (thisPtr->connections_.find(closeConnPtr) ==
                    thisPtr->connections_.end())
                    return;
                thisPtr->readyConnections_.erase(closeConnPtr);
                thisPtr->busyConnections_.erase(closeConnPtr);
                ++thisPtr->failedSqliteConnections_;
                if (thisPtr->failedSqliteConnections_ ==
                    thisPtr->numberOfConnections_)
                {
                    commands.swap(thisPtr->sqlCmdBuffer_);
                    transactions.swap(thisPtr->transCallbacks_);
                }
            }
            // A replacement would lose connection-local settings and possibly
            // an in-memory database. Keep the failed connection out of the pool
            // until the client is recreated, but retain ownership of its
            // thread.
            closeConnPtr->disconnect();
            const auto error = std::make_exception_ptr(
                BrokenConnection("No usable SQLite connections remain"));
            for (const auto &command : commands)
                command->exceptionCallback_(error);
            for (const auto &transaction : transactions)
                (*transaction.first)(nullptr);
            return;
        }
        {
            std::lock_guard<std::mutex> guard(thisPtr->connectionsMutex_);
            thisPtr->readyConnections_.erase(closeConnPtr);
            thisPtr->busyConnections_.erase(closeConnPtr);
            assert(thisPtr->connections_.find(closeConnPtr) !=
                   thisPtr->connections_.end());
            thisPtr->connections_.erase(closeConnPtr);
        }
        // Reconnect after the configured interval
        auto loop = closeConnPtr->loop();
        // closeConnPtr may be not valid. Close the connection file descriptor.
        closeConnPtr->disconnect();
        loop->runAfter(thisPtr->reconnectInterval_,
                       [weakPtr, loop, closeConnPtr] {
                           auto thisPtr = weakPtr.lock();
                           if (!thisPtr)
                               return;

                           thisPtr->newConnection(loop);
                       });
    });
    connPtr->setOkCallback([weakPtr](const DbConnectionPtr &okConnPtr) {
        LOG_TRACE << "connected!";
        auto thisPtr = weakPtr.lock();
        if (!thisPtr)
            return;
        {
            std::lock_guard<std::mutex> guard(thisPtr->connectionsMutex_);
            thisPtr->busyConnections_.insert(
                okConnPtr);  // For new connections, this sentence is
                             // necessary
        }
        thisPtr->handleNewTask(okConnPtr);
    });
    std::weak_ptr<DbConnection> weakConn = connPtr;
    connPtr->setIdleCallback([weakPtr, weakConn]() {
        auto thisPtr = weakPtr.lock();
        if (!thisPtr)
            return;
        auto connPtr = weakConn.lock();
        if (!connPtr)
            return;
        thisPtr->handleNewTask(connPtr);
    });

    {
        std::lock_guard<std::mutex> guard(connectionsMutex_);
        if (closed_)
        {
            // The pool is shutting down; do not start another connection.
            return nullptr;
        }
        connections_.insert(connPtr);
    }

    // Init database connection only after all callbacks are set and connPtr
    // is added to connections_.
    connPtr->init();

    // std::cout<<"newConn end"<<connPtr<<std::endl;
    return connPtr;
}

bool DbClientImpl::hasAvailableConnections() const noexcept
{
    std::lock_guard<std::mutex> lock(connectionsMutex_);
    return (!readyConnections_.empty()) || (!busyConnections_.empty());
}

void DbClientImpl::execSqlWithTimeout(
    const char *sql,
    size_t sqlLength,
    size_t paraNum,
    std::vector<const char *> &&parameters,
    std::vector<int> &&length,
    std::vector<int> &&format,
    ResultCallback &&rcb,
    std::function<void(const std::exception_ptr &)> &&ecb)
{
    DbConnectionPtr conn;
    assert(timeout_ > 0.0);
    auto cmd = std::make_shared<std::weak_ptr<SqlCmd>>();
    bool busy = false;
    bool unavailable = false;
    auto ecpPtr =
        std::make_shared<std::function<void(const std::exception_ptr &)>>(
            std::move(ecb));
    std::weak_ptr<DbClientImpl> weakThis = shared_from_this();
    auto timeoutFlagPtr = std::make_shared<drogon::TaskTimeoutFlag>(
        loops_.getNextLoop(),
        std::chrono::duration<double>(timeout_),
        [cmd, ecpPtr, weakThis]() {
            auto cbPtr = (*cmd).lock();
            // Do not hold the client strongly here: the command owns the timer
            // through its callbacks, so removing the command below would
            // destroy the timer, drop the last reference to the client and
            // destroy it while the pool mutex is held. The lock may only be
            // taken when the client is still alive.
            auto thisPtr = weakThis.lock();
            if (cbPtr && thisPtr)
            {
                std::lock_guard<std::mutex> lock(thisPtr->connectionsMutex_);
                for (auto iter = thisPtr->sqlCmdBuffer_.begin();
                     iter != thisPtr->sqlCmdBuffer_.end();
                     ++iter)
                {
                    if (*iter == cbPtr)
                    {
                        thisPtr->sqlCmdBuffer_.erase(iter);
                        break;
                    }
                }
            }
            (*ecpPtr)(
                std::make_exception_ptr(TimeoutError("SQL execution timeout")));
        });
    auto resultCallback = [rcb = std::move(rcb),
                           timeoutFlagPtr](const Result &result) {
        if (timeoutFlagPtr->done())
            return;
        rcb(result);
    };

    auto exceptionCallback = [ecpPtr,
                              timeoutFlagPtr](const std::exception_ptr &err) {
        if (timeoutFlagPtr->done())
            return;
        (*ecpPtr)(err);
    };

    {
        std::lock_guard<std::mutex> guard(connectionsMutex_);

        if (failedSqliteConnections_ == numberOfConnections_)
        {
            unavailable = true;
        }
        else if (readyConnections_.size() == 0)
        {
            if (sqlCmdBuffer_.size() > 200000)
            {
                // too many queries in buffer;
                busy = true;
            }
            else
            {
                // LOG_TRACE << "Push query to buffer";
                auto command =
                    std::make_shared<SqlCmd>(std::string_view{sql, sqlLength},
                                             paraNum,
                                             std::move(parameters),
                                             std::move(length),
                                             std::move(format),
                                             std::move(resultCallback),
                                             std::move(exceptionCallback));
                sqlCmdBuffer_.emplace_back(command);
                *cmd = command;
            }
        }
        else
        {
            auto iter = readyConnections_.begin();
            busyConnections_.insert(*iter);
            conn = *iter;
            readyConnections_.erase(iter);
        }
    }
    if (conn)
    {
        conn->execSql(std::string_view{sql, sqlLength},
                      paraNum,
                      std::move(parameters),
                      std::move(length),
                      std::move(format),
                      std::move(resultCallback),
                      std::move(exceptionCallback));
        timeoutFlagPtr->runTimer();
        return;
    }

    if (unavailable)
    {
        exceptionCallback(std::make_exception_ptr(
            BrokenConnection("No usable SQLite connections remain")));
        return;
    }
    if (busy)
    {
        exceptionCallback(
            std::make_exception_ptr(Failure("Too many queries in buffer")));
        return;
    }

    timeoutFlagPtr->runTimer();
}

/**
 *
 *  @file RedisConnection.cc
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

#include "RedisTransactionImpl.h"
#include "../../lib/src/TaskTimeoutFlag.h"
using namespace drogon::nosql;

RedisTransactionImpl::RedisTransactionImpl(RedisConnectionPtr connPtr) noexcept
    : connPtr_(std::move(connPtr))
{
}

void RedisTransactionImpl::execute(RedisResultCallback &&resultCallback,
                                   RedisExceptionCallback &&exceptionCallback)
{
    execCommandAsync(
        [thisPtr = shared_from_this(),
         resultCallback =
             std::move(resultCallback)](const RedisResult &result) {
            thisPtr->isExecutedOrCancelled_ = true;
            resultCallback(result);
        },
        std::move(exceptionCallback),
        "EXEC");
}

void RedisTransactionImpl::execCommandAsync(
    RedisResultCallback &&resultCallback,
    RedisExceptionCallback &&exceptionCallback,
    std::string command,
    ...) noexcept
{
    LOG_TRACE << "redis command: " << command;
    std::string formattedCmd;
    va_list args;
    va_start(args, command);
    try
    {
        formattedCmd = RedisConnection::getFormattedCommand(command, args);
    }
    catch (const RedisException &err)
    {
        va_end(args);
        handleFormatError(err, exceptionCallback);
        return;
    }
    va_end(args);
    execFormattedCommandAsync(std::move(formattedCmd),
                              std::move(resultCallback),
                              std::move(exceptionCallback));
}

void RedisTransactionImpl::execCommandArgvAsync(
    RedisResultCallback &&resultCallback,
    RedisExceptionCallback &&exceptionCallback,
    const std::vector<std::string_view> &args) noexcept
{
    std::string formattedCmd;
    try
    {
        formattedCmd = RedisConnection::getFormattedCommand(args);
    }
    catch (const RedisException &err)
    {
        handleFormatError(err, exceptionCallback);
        return;
    }
    execFormattedCommandAsync(std::move(formattedCmd),
                              std::move(resultCallback),
                              std::move(exceptionCallback));
}

void RedisTransactionImpl::execFormattedCommandAsync(
    std::string &&formattedCmd,
    RedisResultCallback &&resultCallback,
    RedisExceptionCallback &&exceptionCallback)
{
    if (isExecutedOrCancelled_)
    {
        exceptionCallback(RedisException(RedisErrorCode::kTransactionCancelled,
                                         "Transaction was cancelled"));
        return;
    }
    if (timeout_ <= 0.0)
    {
        connPtr_->sendFormattedCommand(std::move(formattedCmd),
                                       std::move(resultCallback),
                                       [thisPtr = shared_from_this(),
                                        exceptionCallback =
                                            std::move(exceptionCallback)](
                                           const RedisException &err) {
                                           LOG_ERROR << err.what();
                                           thisPtr->isExecutedOrCancelled_ =
                                               true;
                                           exceptionCallback(err);
                                       });
    }
    else
    {
        auto expCbPtr = std::make_shared<RedisExceptionCallback>(
            std::move(exceptionCallback));
        auto timeoutFlagPtr = std::make_shared<TaskTimeoutFlag>(
            connPtr_->getLoop(),
            std::chrono::duration<double>(timeout_),
            [expCbPtr]() {
                if (*expCbPtr)
                {
                    (*expCbPtr)(RedisException(RedisErrorCode::kTimeout,
                                               "Command execution timeout"));
                }
            });
        connPtr_->sendFormattedCommand(
            std::move(formattedCmd),
            [resultCallback = std::move(resultCallback),
             timeoutFlagPtr](const RedisResult &result) {
                if (timeoutFlagPtr->done())
                {
                    return;
                }
                resultCallback(result);
            },
            [thisPtr = shared_from_this(), expCbPtr, timeoutFlagPtr](
                const RedisException &err) {
                if (timeoutFlagPtr->done())
                {
                    return;
                }
                LOG_ERROR << err.what();
                thisPtr->isExecutedOrCancelled_ = true;
                if (*expCbPtr)
                    (*expCbPtr)(err);
            });
        timeoutFlagPtr->runTimer();
    }
}

void RedisTransactionImpl::handleFormatError(
    const RedisException &err,
    const RedisExceptionCallback &exceptionCallback)
{
    LOG_ERROR << err.what();
    isExecutedOrCancelled_ = true;
    exceptionCallback(err);
}

void RedisTransactionImpl::doBegin()
{
    assert(!isExecutedOrCancelled_);
    execCommandAsync([](const RedisResult & /*result*/) {},
                     [](const RedisException & /*err*/) {},
                     "MULTI");
}

RedisTransactionImpl::~RedisTransactionImpl()
{
    if (!isExecutedOrCancelled_)
    {
        LOG_WARN << "The transaction is not executed before being destroyed";
        connPtr_->sendCommand([](const RedisResult & /*result*/) {},
                              [](const RedisException & /*err*/) {},
                              "DISCARD");
    }
    LOG_TRACE << "transaction is destroyed";
}

/**
 *
 *  @file HttpClientImpl.h
 *  @author An Tao
 *
 *  Copyright 2018, An Tao.  All rights reserved.
 *  https://github.com/an-tao/drogon
 *  Use of this source code is governed by the MIT license
 *  that can be found in the License file.
 *
 *  Drogon
 *
 */

#pragma once

#include <drogon/Cookie.h>
#include <drogon/HttpClient.h>
#include <trantor/net/EventLoop.h>
#include <trantor/net/Resolver.h>
#include <trantor/net/TcpClient.h>
#include <algorithm>
#include <atomic>
#include <cstddef>
#include <functional>
#include <future>
#include <list>
#include <mutex>
#include <optional>
#include <queue>
#include <utility>
#include <vector>
#include "impl_forwards.h"

namespace drogon
{
class HttpClientImpl final : public HttpClient,
                             public std::enable_shared_from_this<HttpClientImpl>
{
  public:
    HttpClientImpl(trantor::EventLoop *loop,
                   const trantor::InetAddress &addr,
                   bool useSSL = false,
                   bool useOldTLS = false,
                   bool validateCert = true,
                   Timeouts timeouts = {0, 0});
    HttpClientImpl(trantor::EventLoop *loop,
                   const std::string &hostString,
                   bool useOldTLS = false,
                   bool validateCert = true,
                   Timeouts timeouts = {0, 0});
    HttpClientImpl(trantor::EventLoop *loop,
                   const std::string &hostString,
                   const std::string &proxyUrl,
                   bool useOldTLS,
                   bool validateCert,
                   Timeouts timeouts = {0, 0});
    void sendRequest(const HttpRequestPtr &req,
                     const HttpReqCallback &callback,
                     double timeout = 0) override;
    void sendRequest(const HttpRequestPtr &req,
                     HttpReqCallback &&callback,
                     double timeout = 0) override;

    trantor::EventLoop *getLoop() override
    {
        return loop_;
    }

    void setPipeliningDepth(size_t depth) override
    {
        pipeliningDepth_ = depth;
    }

    ~HttpClientImpl();

    void enableCookies(bool flag = true) override
    {
        enableCookies_ = flag;
    }

    void addCookie(const std::string &key, const std::string &value) override
    {
        validCookies_.emplace_back(Cookie(key, value));
    }

    void addCookie(const Cookie &cookie) override
    {
        validCookies_.emplace_back(cookie);
    }

    void addHeader(std::string field, const std::string &value) override
    {
        std::transform(field.begin(),
                       field.end(),
                       field.begin(),
                       [](unsigned char c) { return tolower(c); });
        headers_[std::move(field)] = value;
    }

    size_t bytesSent() const override
    {
        return bytesSent_;
    }

    size_t bytesReceived() const override
    {
        return bytesReceived_;
    }

    void setUserAgent(const std::string &userAgent) override
    {
        userAgent_ = userAgent;
    }

    uint16_t port() const override
    {
        return serverAddr_.toPort();
    }

    std::string host() const override
    {
        if (domain_.empty())
            return serverAddr_.toIp();
        return domain_;
    }

    bool secure() const override
    {
        return useSSL_;
    }

    void setCertPath(const std::string &cert, const std::string &key) override;
    void addSSLConfigs(const std::vector<std::pair<std::string, std::string>>
                           &sslConfCmds) override;

    void setSockOptCallback(std::function<void(int)> cb) override
    {
        sockOptCallback_ = std::move(cb);
    }

    std::size_t outstandingRequests() const override
    {
        return outstandingRequests_.load(std::memory_order_relaxed);
    }

    std::size_t requestsBufferSize() override
    {
        return requestsBufferSize_.load(std::memory_order_relaxed);
    }

  private:
    struct PendingRequest;
    using PendingRequestPtr = std::shared_ptr<PendingRequest>;
    using RequestBuffer = std::list<PendingRequestPtr>;

    struct PendingRequest
    {
        HttpRequestPtr request;
        HttpReqCallback callback;
        std::shared_ptr<HttpClientImpl> client;
        // An iterator to this submission while queued, or end() once sent.
        RequestBuffer::iterator bufferPosition;
        bool isHead{false};

        void complete(ReqResult result, const HttpResponsePtr &response);
    };

    enum class TimeoutKind
    {
        Total,
        Connect,
        Response
    };

    void startTimeout(const PendingRequestPtr &pending,
                      double seconds,
                      TimeoutKind kind);
    void enqueueRequest(const PendingRequestPtr &pending);
    void expireBufferedRequest(const PendingRequestPtr &pending,
                               TimeoutKind kind);
    void removeBufferedRequest(const PendingRequestPtr &pending);

    struct Proxy
    {
        std::string host;
        trantor::InetAddress address;
        std::string targetAuthority;
        bool targetPortSpecified;
    };

    std::shared_ptr<trantor::TcpClient> tcpClientPtr_;
    trantor::EventLoop *loop_;
    trantor::InetAddress serverAddr_;
    bool useSSL_;
    bool validateCert_;
    std::optional<Proxy> proxy_;
    bool tunnelReady_{false};
    bool connectionClosing_{false};

    bool usesTunnel() const
    {
        return proxy_ && useSSL_;
    }

    const trantor::InetAddress &connectAddress() const
    {
        return proxy_ ? proxy_->address : serverAddr_;
    }

    trantor::TLSPolicyPtr makeTlsPolicy() const;
    void sendBufferedRequests(const trantor::TcpConnectionPtr &connPtr);
    void onProxyConnectResponse(const trantor::TcpConnectionPtr &connPtr,
                                trantor::MsgBuffer *msg);
    void sendReq(const trantor::TcpConnectionPtr &connPtr,
                 const PendingRequestPtr &pending);
    void sendRequestInLoop(const HttpRequestPtr &req,
                           HttpReqCallback &&callback,
                           double timeout);
    void handleCookies(const HttpResponseImplPtr &resp);
    bool handleResponse(const HttpResponseImplPtr &resp,
                        const trantor::TcpConnectionPtr &connPtr);
    void createTcpClient(const trantor::InetAddress &address);
    void connectToEndpoint();
    std::queue<PendingRequestPtr> pipeliningCallbacks_;
    RequestBuffer requestsBuffer_;
    const Timeouts timeouts_;
    void onRecvMessage(const trantor::TcpConnectionPtr &, trantor::MsgBuffer *);
    void onError(ReqResult result);
    std::string domain_;
    bool isDomainName_{true};  // true if domain_ is name
    std::atomic<std::size_t> outstandingRequests_{0};
    std::atomic<std::size_t> requestsBufferSize_{0};
    size_t pipeliningDepth_{0};
    bool enableCookies_{false};
    std::vector<Cookie> validCookies_;
    SafeStringMap<std::string> headers_;
    size_t bytesSent_{0};
    size_t bytesReceived_{0};
    bool dns_{false};
    std::shared_ptr<trantor::Resolver> resolverPtr_;
    bool useOldTLS_{false};
    std::string userAgent_{"DrogonClient"};
    std::vector<std::pair<std::string, std::string>> sslConfCmds_;
    std::string clientCertPath_;
    std::string clientKeyPath_;
    std::function<void(int)> sockOptCallback_;
};

using HttpClientImplPtr = std::shared_ptr<HttpClientImpl>;
}  // namespace drogon

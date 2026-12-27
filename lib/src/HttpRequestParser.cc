/**
 *
 *  HttpRequestParser.cc
 *  An Tao
 *
 *  Copyright 2018, An Tao.  All rights reserved.
 *  https://github.com/an-tao/drogon
 *  Use of this source code is governed by a MIT license
 *  that can be found in the License file.
 *
 *  Drogon
 *
 */

#include "HttpRequestParser.h"
#include <drogon/HttpTypes.h>
#include <trantor/utils/Logger.h>
#include <trantor/utils/MsgBuffer.h>
#include <algorithm>
#include <cerrno>
#include <cctype>
#include <cstdlib>
#include <iostream>
#include <string_view>
#include "HttpAppFrameworkImpl.h"
#include "HttpRequestImpl.h"
#include "HttpResponseImpl.h"
#include "HttpUtils.h"

using namespace trantor;
using namespace drogon;

static constexpr size_t CRLF_LEN = 2;            // strlen("crlf")
static constexpr size_t METHOD_MAX_LEN = 7;      // strlen("OPTIONS")
static constexpr size_t TRUNK_LEN_MAX_LEN = 16;  // 0xFFFFFFFF,FFFFFFFF

static constexpr size_t TRAILERS_MAX_LEN = 64 * 1024;

// RFC 9112 Section 7: transfer coding names are case-insensitive.
static bool isChunkedCoding(std::string_view coding)
{
    constexpr std::string_view kChunked{"chunked"};
    return std::equal(coding.begin(),
                      coding.end(),
                      kChunked.begin(),
                      kChunked.end(),
                      [](char a, char b) {
                          return tolower(static_cast<unsigned char>(a)) == b;
                      });
}

// RFC 9110 Section 5: a field line is a token, a colon and a value that
// contains no CR, LF or NUL.
static bool isValidTrailerLine(std::string_view line)
{
    constexpr std::string_view kTokenPunct{"!#$%&'*+-.^_`|~"};
    const auto colon = line.find(':');
    if (colon == 0 || colon == std::string_view::npos)
        return false;
    const auto name = line.substr(0, colon);
    if (!std::all_of(name.begin(), name.end(), [&](char c) {
            return isalnum(static_cast<unsigned char>(c)) ||
                   kTokenPunct.find(c) != std::string_view::npos;
        }))
        return false;
    constexpr std::string_view kForbidden{"\r\n\0", 3};
    return line.find_first_of(kForbidden, colon + 1) == std::string_view::npos;
}

HttpRequestParser::HttpRequestParser(const trantor::TcpConnectionPtr &connPtr)
    : status_(HttpRequestParseStatus::kExpectMethod),
      loop_(connPtr->getLoop()),
      conn_(connPtr)
{
}

bool HttpRequestParser::processRequestLine(const char *begin, const char *end)
{
    bool succeed = false;
    const char *start = begin;
    const char *space = std::find(start, end, ' ');
    if (space != end)
    {
        const char *slash = std::find(start, space, '/');
        if (slash != start && slash + 1 < space && *(slash + 1) == '/')
        {
            // scheme precedents
            slash = std::find(slash + 2, space, '/');
        }
        const char *question = std::find(slash, space, '?');
        if (slash != space)
        {
            request_->setPath(slash, question);
        }
        else
        {
            // An empty abs_path is equivalent to an abs_path of "/"
            request_->setPath("/");
        }
        if (question != space)
        {
            request_->setQuery(question + 1, space);
        }
        start = space + 1;
        succeed = end - start == 8 && std::equal(start, end - 1, "HTTP/1.");
        if (succeed)
        {
            if (*(end - 1) == '1')
            {
                request_->setVersion(Version::kHttp11);
            }
            else if (*(end - 1) == '0')
            {
                request_->setVersion(Version::kHttp10);
            }
            else
            {
                succeed = false;
            }
        }
    }
    return succeed;
}

HttpRequestImplPtr HttpRequestParser::makeRequestForPool(HttpRequestImpl *ptr)
{
    return std::shared_ptr<HttpRequestImpl>(
        ptr, [weakPtr = weak_from_this()](HttpRequestImpl *p) {
            auto thisPtr = weakPtr.lock();
            if (thisPtr)
            {
                if (thisPtr->loop_->isInLoopThread())
                {
                    p->reset();
                    thisPtr->requestsPool_.emplace_back(
                        thisPtr->makeRequestForPool(p));
                }
                else
                {
                    auto &loop = thisPtr->loop_;
                    loop->queueInLoop([thisPtr = std::move(thisPtr), p]() {
                        p->reset();
                        thisPtr->requestsPool_.emplace_back(
                            thisPtr->makeRequestForPool(p));
                    });
                }
            }
            else
            {
                delete p;
            }
        });
}

void HttpRequestParser::reset()
{
    assert(loop_->isInLoopThread());
    pendingStream_.reset();
    remainContentLength_ = 0;
    trailersLength_ = 0;
    status_ = HttpRequestParseStatus::kExpectMethod;
    if (requestsPool_.empty())
    {
        request_ = makeRequestForPool(new HttpRequestImpl(loop_));
    }
    else
    {
        auto req = std::move(requestsPool_.back());
        requestsPool_.pop_back();
        request_ = std::move(req);
        request_->setCreationDate(trantor::Date::now());
    }
}

/**
 * @return return -HttpStatusCode if encounters any http errors in request
 * @return return -1 if encounters any other errors in request
 * @return return 0 if request is not ready
 * @return return 1 if request is ready
 * @return return 2 if request is ready and entering stream mode
 * @return return 3 if request header is ready and entering stream mode
 */
int HttpRequestParser::parseRequest(MsgBuffer *buf)
{
    while (true)
    {
        switch (status_)
        {
            case (HttpRequestParseStatus::kExpectMethod):
            {
                auto *space = std::find(buf->peek(),
                                        (const char *)buf->beginWrite(),
                                        ' ');
                // no space in buffer
                if (space == buf->beginWrite())
                {
                    if (buf->readableBytes() > METHOD_MAX_LEN)
                    {
                        return -k400BadRequest;
                    }
                    return 0;
                }
                // try read method
                if (!request_->setMethod(buf->peek(), space))
                {
                    return -k405MethodNotAllowed;
                }
                status_ = HttpRequestParseStatus::kExpectRequestLine;
                buf->retrieveUntil(space + 1);
                continue;
            }
            case HttpRequestParseStatus::kExpectRequestLine:
            {
                const char *crlf = buf->findCRLF();
                if (!crlf)
                {
                    if (buf->readableBytes() >= 64 * 1024)
                    {
                        /// The limit for request line is 64K bytes. response
                        /// k414RequestURITooLarge
                        /// TODO: Make this configurable?
                        return -k414RequestURITooLarge;
                    }
                    return 0;
                }
                if (!processRequestLine(buf->peek(), crlf))
                {
                    // error
                    return -k400BadRequest;
                }
                buf->retrieveUntil(crlf + CRLF_LEN);
                status_ = HttpRequestParseStatus::kExpectHeaders;
                continue;
            }
            case HttpRequestParseStatus::kExpectHeaders:
            {
                const char *crlf = buf->findCRLF();
                if (!crlf)
                {
                    if (buf->readableBytes() >= 64 * 1024)
                    {
                        /// The limit for every request header is 64K bytes;
                        /// TODO: Make this configurable?
                        return -k400BadRequest;
                    }
                    return 0;
                }

                const std::string_view line(buf->peek(), crlf - buf->peek());
                if (!line.empty())
                {
                    if (!request_->addHeader(line))
                        return -k400BadRequest;
                    buf->retrieveUntil(crlf + CRLF_LEN);
                    continue;
                }
                buf->retrieveUntil(crlf + CRLF_LEN);
                // end of headers

                // We might want a kProcessHeaders status for code readability
                // and maintainability.

                // process header information
                auto &len = request_->getHeaderBy("content-length");
                auto &encode = request_->getHeaderBy("transfer-encoding");
                if (!len.empty() && !encode.empty())
                {
                    // RFC 9112 Section 6.3:
                    // Messages containing both Content-Length and
                    // Transfer-Encoding are ambiguous and might indicate
                    // request smuggling. Reject such requests to avoid
                    // inconsistent message framing.
                    return -k400BadRequest;
                }
                if (!len.empty())
                {
                    size_t contentLength = 0;
                    if (!parseContentLength(len, contentLength))
                    {
                        return -k400BadRequest;
                    }
                    remainContentLength_ = contentLength;
                    request_->contentLengthHeaderValue_ = remainContentLength_;
                    if (remainContentLength_ == 0)
                    {
                        // content-length = 0, request is over.
                        status_ = HttpRequestParseStatus::kGotAll;
                    }
                    else
                    {
                        status_ = HttpRequestParseStatus::kExpectBody;
                    }
                }
                else
                {
                    if (encode.empty())
                    {
                        // no content-length and no transfer-encoding,
                        // request is over.
                        status_ = HttpRequestParseStatus::kGotAll;
                    }
                    else if (isChunkedCoding(encode))
                    {
                        status_ = HttpRequestParseStatus::kExpectChunkLen;
                    }
                    else
                    {
                        return -k501NotImplemented;
                    }
                }

                // Check max body size
                if (remainContentLength_ >
                    HttpAppFrameworkImpl::instance().getClientMaxBodySize())
                {
                    return -k413RequestEntityTooLarge;
                }

                // Check expect:100-continue
                auto &expect = request_->expect();
                // RFC 9110 Section 10.1.1: expectation names are
                // case-insensitive.
                constexpr std::string_view kContinue{"100-continue"};
                if (std::equal(expect.begin(),
                               expect.end(),
                               kContinue.begin(),
                               kContinue.end(),
                               [](char a, char b) {
                                   return tolower(static_cast<unsigned char>(
                                              a)) == b;
                               }) &&
                    request_->getVersion() >= Version::kHttp11)
                {
                    // There is nothing to negotiate when the framing indicates
                    // that the request has no body. RFC 9110 Section 10.1.1
                    // permits omitting the interim response in this case. A
                    // chunked body has no Content-Length yet, so it counts as
                    // a body.
                    if (remainContentLength_ != 0 ||
                        status_ == HttpRequestParseStatus::kExpectChunkLen)
                    {
                        // rfc2616-8.2.3
                        // TODO: consider adding an AOP for expect header
                        auto connPtr = conn_.lock();  // ugly
                        if (!connPtr)
                        {
                            return -1;
                        }
                        auto resp = HttpResponse::newHttpResponse();
                        resp->setStatusCode(k100Continue);
                        auto httpString =
                            static_cast<HttpResponseImpl *>(resp.get())
                                ->renderToBuffer();
                        connPtr->send(std::move(*httpString));
                    }
                }
                else if (!expect.empty())
                {
                    LOG_WARN << "417ExpectationFailed for \"" << expect << "\"";
                    return -k417ExpectationFailed;
                }

                assert(status_ == HttpRequestParseStatus::kGotAll ||
                       status_ == HttpRequestParseStatus::kExpectBody ||
                       status_ == HttpRequestParseStatus::kExpectChunkLen);

                if (app().isRequestStreamEnabled())
                {
                    request_->streamStart();
                    if (status_ == HttpRequestParseStatus::kGotAll)
                    {
                        ++requestsCounter_;
                        return 2;
                    }
                    else
                    {
                        return 3;
                    }
                }

                // Reserve space for full body in non-stream mode.
                // For stream mode requests that match a non-stream handler,
                // we will reserve full body before waitForStreamFinish().
                if (remainContentLength_)
                {
                    request_->reserveBodySize(remainContentLength_);
                }
                continue;
            }
            case HttpRequestParseStatus::kExpectBody:
            {
                size_t bytesToConsume =
                    remainContentLength_ <= buf->readableBytes()
                        ? remainContentLength_
                        : buf->readableBytes();
                if (bytesToConsume)
                {
                    request_->appendToBody(buf->peek(), bytesToConsume);
                    buf->retrieve(bytesToConsume);
                    remainContentLength_ -= bytesToConsume;
                }

                if (remainContentLength_ == 0)
                {
                    status_ = HttpRequestParseStatus::kGotAll;
                    ++requestsCounter_;
                    return 1;
                }
                // readableBytes() == 0, function should return.
                return 0;
            }
            case HttpRequestParseStatus::kExpectChunkLen:
            {
                const char *crlf = buf->findCRLF();
                if (!crlf)
                {
                    if (buf->readableBytes() > TRUNK_LEN_MAX_LEN + CRLF_LEN)
                    {
                        return -k400BadRequest;
                    }
                    return 0;
                }
                // chunk length line
                std::string len(buf->peek(), crlf - buf->peek());
                // strtoull accepts leading whitespace and signs; reject them.
                if (len.empty() ||
                    !isxdigit(static_cast<unsigned char>(len[0])))
                {
                    return -k400BadRequest;
                }
                char *end = nullptr;
                errno = 0;
                currentChunkLength_ =
                    static_cast<size_t>(strtoull(len.c_str(), &end, 16));
                if (errno == ERANGE)
                {
                    return -k413RequestEntityTooLarge;
                }
                if (*end != '\0' && *end != ';' && *end != ' ' && *end != '\t')
                {
                    return -k400BadRequest;
                }
                if (currentChunkLength_ != 0)
                {
                    const size_t maxBody =
                        HttpAppFrameworkImpl::instance().getClientMaxBodySize();
                    if (remainContentLength_ > maxBody ||
                        currentChunkLength_ > maxBody - remainContentLength_)
                    {
                        return -k413RequestEntityTooLarge;
                    }
                    status_ = HttpRequestParseStatus::kExpectChunkBody;
                }
                else
                {
                    status_ = HttpRequestParseStatus::kExpectLastEmptyChunk;
                }
                buf->retrieveUntil(crlf + CRLF_LEN);
                continue;
            }
            case HttpRequestParseStatus::kExpectChunkBody:
            {
                if (buf->readableBytes() < (currentChunkLength_ + CRLF_LEN))
                {
                    return 0;
                }
                if (*(buf->peek() + currentChunkLength_) != '\r' ||
                    *(buf->peek() + currentChunkLength_ + 1) != '\n')
                {
                    // error!
                    return -k400BadRequest;
                }
                request_->appendToBody(buf->peek(), currentChunkLength_);
                buf->retrieve(currentChunkLength_ + CRLF_LEN);
                remainContentLength_ += currentChunkLength_;
                currentChunkLength_ = 0;
                status_ = HttpRequestParseStatus::kExpectChunkLen;
                continue;
            }
            case HttpRequestParseStatus::kExpectLastEmptyChunk:
            {
                // The last chunk is followed by optional trailer fields and
                // an empty line.
                const char *crlf = buf->findCRLF();
                if (!crlf)
                {
                    if (trailersLength_ + buf->readableBytes() >=
                        TRAILERS_MAX_LEN)
                    {
                        return -k400BadRequest;
                    }
                    return 0;
                }
                const std::string_view line(buf->peek(), crlf - buf->peek());
                if (!line.empty())
                {
                    trailersLength_ += line.size() + CRLF_LEN;
                    if (trailersLength_ > TRAILERS_MAX_LEN ||
                        !isValidTrailerLine(line))
                    {
                        return -k400BadRequest;
                    }
                    // RFC 9112 Section 7.1.2 allows discarding trailer fields.
                    // They must not be merged into the headers.
                    buf->retrieveUntil(crlf + CRLF_LEN);
                    continue;
                }
                buf->retrieve(CRLF_LEN);

                if (!request_->isStreamMode())
                {
                    // Previously we only have non-stream mode, drogon handled
                    // chunked encoding internally, and give user a regular
                    // request as if it has a content-length header.
                    //
                    // We have to keep compatibility for non-stream mode.
                    //
                    // But I don't think it's a good implementation. We should
                    // instead add an api to access real content-length of
                    // requests.
                    // Now HttpRequest::realContentLength() is added, and user
                    // should no longer parse content-length header by
                    // themselves.
                    //
                    // NOTE: request forward behavior may be infected in stream
                    // mode, we should check it out.
                    request_->addHeader("content-length",
                                        std::to_string(
                                            request_->realContentLength()));
                    request_->removeHeaderBy("transfer-encoding");
                }
                status_ = HttpRequestParseStatus::kGotAll;
                ++requestsCounter_;
                return 1;
            }
            case HttpRequestParseStatus::kGotAll:
            {
                ++requestsCounter_;
                return 1;
            }
        }
    }
    return -1;  // won't reach here, just to make compiler happy
}

void HttpRequestParser::pushRequestToPipelining(const HttpRequestPtr &req,
                                                bool isHeadMethod)
{
    assert(loop_->isInLoopThread());
    requestPipelining_.push_back({req, {nullptr, isHeadMethod}});
}

/**
 * @return returns true if the the response is the first in pipeline
 */
bool HttpRequestParser::pushResponseToPipelining(const HttpRequestPtr &req,
                                                 HttpResponsePtr resp)
{
    assert(loop_->isInLoopThread());
    for (size_t i = 0; i != requestPipelining_.size(); ++i)
    {
        if (requestPipelining_[i].first == req)
        {
            requestPipelining_[i].second.first = std::move(resp);
            return i == 0;
        }
    }
    assert(false);  // Should always find a match
    return false;
}

void HttpRequestParser::popReadyResponses(
    std::vector<std::pair<HttpResponsePtr, bool>> &buffer)
{
    while (!requestPipelining_.empty() &&
           requestPipelining_.front().second.first)
    {
        buffer.push_back(std::move(requestPipelining_.front().second));
        requestPipelining_.pop_front();
    }
}

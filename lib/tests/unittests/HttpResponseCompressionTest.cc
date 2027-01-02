#include <drogon/drogon_test.h>
#include <drogon/HttpResponse.h>
#include "../../lib/src/HttpResponseImpl.h"

using namespace drogon;

DROGON_TEST(ByteRangeIsNotCompressed)
{
    HttpResponseImpl resp;
    resp.setContentTypeCode(CT_TEXT_PLAIN);
    resp.setBody(std::string(2048, 'a'));
    resp.setStatusCode(k200OK);
    CHECK(resp.shouldBeCompressed());

    resp.setStatusCode(k206PartialContent);
    CHECK(resp.shouldBeCompressed());

    resp.addHeader("Content-Range", "items 0-9/100");
    CHECK(resp.shouldBeCompressed());

    resp.addHeader("Content-Range", "bytes 0-2047/4096");
    CHECK(resp.shouldBeCompressed() == false);
}

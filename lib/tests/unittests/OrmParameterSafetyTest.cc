#include <drogon/drogon_test.h>
#include <drogon/orm/ArrayParser.h>

using namespace drogon::orm;

DROGON_TEST(ArrayParserStopsAtTerminator)
{
    // A truncated array: the bytes after the NUL must not be read.
    const char input[] = "{1,2\0,9}";
    ArrayParser parser(input);
    CHECK(parser.getNext().first == ArrayParser::juncture::row_start);
    auto value = parser.getNext();
    CHECK(value.first == ArrayParser::juncture::string_value);
    CHECK(value.second == "1");
    value = parser.getNext();
    CHECK(value.first == ArrayParser::juncture::string_value);
    CHECK(value.second == "2");
    CHECK(parser.getNext().first == ArrayParser::juncture::done);
}

#include <drogon/drogon_test.h>
#include <drogon/utils/Utilities.h>
#include <drogon/utils/OStringStream.h>
#include <cmath>
#include <cstdlib>
#include <limits>
#include <string>

namespace
{
template <typename T>
T parseBack(const std::string &s);

template <>
float parseBack<float>(const std::string &s)
{
    return std::strtof(s.c_str(), nullptr);
}

template <>
double parseBack<double>(const std::string &s)
{
    return std::strtod(s.c_str(), nullptr);
}

template <typename T>
void checkRoundTrip(const std::shared_ptr<drogon::test::CaseBase> &TEST_CTX,
                    T val)
{
    const std::string s = drogon::utils::floatToString(val);
    if (std::isnan(val))
    {
        CHECK(std::isnan(parseBack<T>(s)));
        return;
    }
    if (std::isinf(val))
    {
        const T parsed = parseBack<T>(s);
        CHECK(std::isinf(parsed));
        CHECK(std::signbit(parsed) == std::signbit(val));
        return;
    }
    CHECK(s.find('e') == std::string::npos);
    CHECK(s.find('E') == std::string::npos);
    const T parsed = parseBack<T>(s);
    CHECK(parsed == val);
    if (val == T(0))
    {
        CHECK(std::signbit(parsed) == std::signbit(val));
    }
}
}  // namespace

DROGON_TEST(FloatToStringTest)
{
    auto testType = [&TEST_CTX](auto typeTag) {
        using T = decltype(typeTag);
        checkRoundTrip<T>(TEST_CTX, T(0.0));
        checkRoundTrip<T>(TEST_CTX, T(-0.0));
        checkRoundTrip<T>(TEST_CTX, T(0.1));
        checkRoundTrip<T>(TEST_CTX, T(1.5));
        checkRoundTrip<T>(TEST_CTX, T(1.23456789));
        checkRoundTrip<T>(TEST_CTX, T(100000.0));
        checkRoundTrip<T>(TEST_CTX, T(1e-10));
        checkRoundTrip<T>(TEST_CTX, T(1e20));
        checkRoundTrip<T>(TEST_CTX, std::numeric_limits<T>::max());
        checkRoundTrip<T>(TEST_CTX, std::numeric_limits<T>::min());
        checkRoundTrip<T>(TEST_CTX, std::numeric_limits<T>::denorm_min());
        checkRoundTrip<T>(TEST_CTX, std::numeric_limits<T>::infinity());
        checkRoundTrip<T>(TEST_CTX, -std::numeric_limits<T>::infinity());
        checkRoundTrip<T>(TEST_CTX, std::numeric_limits<T>::quiet_NaN());
    };

    testType(float{});
    testType(double{});

    CHECK(drogon::utils::floatToString(1.5) == "1.5");
    CHECK(drogon::utils::floatToString(100000.0) == "100000");

    drogon::OStringStream oss;
    oss << 1.5 << " " << 100000.0f << " " << 42;
    CHECK(oss.str() == "1.5 100000 42");
}

DROGON_TEST(OStringStreamFloatingPointTest)
{
    auto format = [](auto value) {
        drogon::OStringStream ss;
        ss << value;
        return ss.str();
    };
    CHECK(format(1e-10) == "0.0000000001");
    CHECK(format(100000000.0) == "100000000");
    CHECK(format(0.1234567890123) == "0.1234567890123");

    const double d = std::numeric_limits<double>::denorm_min();
    CHECK(format(d) == drogon::utils::floatToString(d));
    const float f = std::numeric_limits<float>::denorm_min();
    CHECK(format(f) == drogon::utils::floatToString(f));
}

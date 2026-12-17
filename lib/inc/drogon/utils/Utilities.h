/**
 *
 *  @file Utilities.h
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

#pragma once

#include <drogon/exports.h>
#include <trantor/utils/Date.h>
#include <trantor/utils/Funcs.h>
#include <trantor/utils/Utilities.h>
#include <trantor/utils/LogStream.h>
#include <memory>
#include <string>
#include <vector>
#include <set>
#include <limits>
#include <sstream>
#include <algorithm>
#include <filesystem>
#include <string_view>
#include <unordered_map>
#include <type_traits>
#ifdef _WIN32
#include <time.h>
DROGON_EXPORT char *strptime(const char *s, const char *f, struct tm *tm);
DROGON_EXPORT time_t timegm(struct tm *tm);
#endif
namespace drogon
{
namespace internal
{
template <typename T, typename = void>
struct CanConvertFromStringStream : std::false_type
{
};

template <typename T>
struct CanConvertFromStringStream<
    T,
    std::void_t<decltype(std::declval<std::stringstream &>() >>
                         std::declval<T &>())>> : std::true_type
{
};

template <typename T>
struct CanConstructFromString : std::is_constructible<T, std::string>
{
};

template <typename T>
struct CanConvertFromString : std::is_assignable<T &, std::string>
{
};

}  // namespace internal

/**
 * @brief Get the HTTP messages corresponding to the HTTP status codes
 *
 * @param code HTTP status code
 *
 * @return the corresponding message
 */
DROGON_EXPORT const std::string_view &statusCodeToString(int code);

namespace utils
{
/// Determine if the string is an integer
DROGON_EXPORT bool isInteger(std::string_view str);

/// Determine if the string is base64 encoded
DROGON_EXPORT bool isBase64(std::string_view str);

/// Determine if the string is well-formed UTF-8
DROGON_EXPORT bool isValidUTF8(std::string_view str);

/// Generate random a string
/**
 * @param length The string length
 * The returned string consists of uppercase and lowercase letters and numbers
 */
DROGON_EXPORT std::string genRandomString(int length);

/// Convert a binary string to hex format
DROGON_EXPORT std::string binaryStringToHex(const unsigned char *ptr,
                                            size_t length,
                                            bool lowerCase = false);

/// Get a binary string from hexadecimal format
DROGON_EXPORT std::string hexToBinaryString(const char *ptr, size_t length);

/// Get a binary vector from hexadecimal format
DROGON_EXPORT std::vector<char> hexToBinaryVector(const char *ptr,
                                                  size_t length);

DROGON_EXPORT void binaryStringToHex(const char *ptr,
                                     size_t length,
                                     char *out,
                                     bool lowerCase = false);

/// Split the string into multiple separated strings.
/**
 * @param str string to split
 * @param separator element separator
 * @param acceptEmptyString if true, empty strings are accepted in the
 * result, for example, splitting the ",1,2,,3," by "," produces
 * ["","1","2","","3",""]
 */
inline std::vector<std::string> splitString(const std::string &str,
                                            const std::string &separator,
                                            bool acceptEmptyString = false)
{
    return trantor::splitString(str, separator, acceptEmptyString);
}

/**
 * @brief Count UTF-8 code points in a string.
 *
 * @param str UTF-8 string.
 *
 * @return Number of UTF-8 code points.
 */
inline size_t utf8Length(std::string_view str)
{
    size_t length = 0;

    for (size_t i = 0; i < str.size();)
    {
        unsigned char ch = static_cast<unsigned char>(str[i]);

        if ((ch & 0b10000000) == 0)
        {
            ++i;
        }
        else if ((ch & 0b11100000) == 0b11000000 && i + 1 < str.size() &&
                 (static_cast<unsigned char>(str[i + 1]) & 0b11000000) ==
                     0b10000000)
        {
            i += 2;
        }
        else if ((ch & 0b11110000) == 0b11100000 && i + 2 < str.size() &&
                 (static_cast<unsigned char>(str[i + 1]) & 0b11000000) ==
                     0b10000000 &&
                 (static_cast<unsigned char>(str[i + 2]) & 0b11000000) ==
                     0b10000000)
        {
            i += 3;
        }
        else if ((ch & 0b11111000) == 0b11110000 && i + 3 < str.size() &&
                 (static_cast<unsigned char>(str[i + 1]) & 0b11000000) ==
                     0b10000000 &&
                 (static_cast<unsigned char>(str[i + 2]) & 0b11000000) ==
                     0b10000000 &&
                 (static_cast<unsigned char>(str[i + 3]) & 0b11000000) ==
                     0b10000000)
        {
            i += 4;
        }
        else
        {
            ++i;
        }

        ++length;
    }

    return length;
}

DROGON_EXPORT std::set<std::string> splitStringToSet(
    const std::string &str,
    const std::string &separator);

/*! \brief Compare two string_views for equality, ignoring case.
 *  \warning This is locale dependent
 *  \param[in] str1 The first string_view.
 *  \param[in] str2 The second string_view.
 *  \return true if the string_views are equal, ignoring case; false otherwise.
 */
inline bool ci_equals(std::string_view str1, std::string_view str2)
{
    if (str1.size() != str2.size())
        return false;
    return std::equal(str1.begin(),
                      str1.end(),
                      str2.begin(),
                      [](unsigned char a, unsigned char b) {
                          return std::tolower(a) == std::tolower(b);
                      });
}

/*! \details Trim leading and trailing spaces and tabs from a string_view,
 *           modifying it.
 *  \param[in,out] str The string_view to trim.
 *  \return The trimmed string_view.
 */
inline std::string_view &trim_inplace(std::string_view &str)
{
    auto pos = str.find_first_not_of(" \t");
    // defeat Windows macro "min"
    str.remove_prefix((std::min)(pos, str.size()));
    if (str.empty())
        return str;
    pos = str.find_last_not_of(" \t");
    str.remove_suffix(str.size() - pos - 1);
    return str;
}

/*! \brief Trim leading and trailing spaces and tabs from a string_view.
 *  \param[in] str The string_view to trim.
 *  \return A string_view with leading and trailing spaces and tabs removed.
 */
inline std::string_view trim(std::string_view str)
{
    return trim_inplace(str);
}

/*! \brief Trim leading and trailing spaces and tabs from a rvalue string.
 *  \param[in] str The string to trim.
 *  \return The string with leading and trailing spaces and tabs removed.
 */
inline std::string trim(std::string &&str)
{
    auto pos = str.find_last_not_of(" \t");
    if (pos == std::string::npos)
        return {};
    str.resize(pos + 1);
    pos = str.find_first_not_of(" \t");
    if (pos > 0)
        str.erase(0, pos);
    return str;
}

/*! \brief Split a string_view into a vector of string_views.
 *  \param[in] str The string_view to split.
 *  \param[in] separator The separator to use for splitting.
 *  \param[in] trimValues Whether to trim whitespace from the resulting
 *                        string_views.
 *  \param[in] acceptEmptyString Whether to include empty strings in the result.
 *  \return A vector of string_views obtained by splitting the input
 *          string_view.
 */
inline std::vector<std::string_view> splitStringView(
    std::string_view str,
    std::string_view separator,
    bool trimValues = true,
    bool acceptEmptyString = false)
{
    std::vector<std::string_view> result;
    if (separator.empty())
    {
        if (trimValues)
            trim_inplace(str);
        if (acceptEmptyString || !str.empty())
            result.push_back(str);
        return result;
    }
    size_t start = 0;
    size_t end = 0;
    while ((end = str.find(separator, start)) != std::string_view::npos)
    {
        auto token = str.substr(start, end - start);
        if (trimValues)
            trim_inplace(token);
        if (acceptEmptyString || !token.empty())
            result.push_back(token);
        start = end + separator.size();
    }
    auto token = str.substr(start);
    if (trimValues)
        trim_inplace(token);
    if (acceptEmptyString || !token.empty())
    {
        result.push_back(token);
    }
    return result;
}

/*! \brief Split a string_view into a set of string_views.
 *  \copyparams splitStringView
 *  \return A set of (unique) string_views obtained by splitting the input
 *          string_view.
 *  \note Uniqueness is case-sensitive: "A" and "a" are considered different
 *        values.
 */
inline std::set<std::string_view> splitStringViewToSet(
    std::string_view str,
    std::string_view separator,
    bool trimValues = true,
    bool acceptEmptyString = false)
{
    auto v = splitStringView(str, separator, trimValues, acceptEmptyString);
    return std::set<std::string_view>(v.begin(), v.end());
}

/*! \brief Join a vector of string_view into a string.
 *  \param[in] strs The vector of string_views to join.
 *  \param[in] separator The separator to use between string_views.
 *  \return A single string obtained by joining the input string_views with the
 *          specified separator.
 *  \note Empty values are skipped.
 */
inline std::string joinStringViews(const std::vector<std::string_view> &strs,
                                   std::string_view separator)
{
    std::string result;
    for (std::string_view str : strs)
    {
        if (trim_inplace(str).empty())
            continue;
        if (!result.empty())
            result.append(separator);
        result.append(str);
    }
    return result;
}

/*! \brief Join a set of string_view into a string.
 *  \param[in] strs The set of string_views to join.
 *  \param[in] separator The separator to use between string_views.
 *  \return A single string obtained by joining the input string_views with the
 *          specified separator.
 *  \note Empty values are skipped.
 */
inline std::string joinStringViews(const std::set<std::string_view> &strs,
                                   std::string_view separator)
{
    return joinStringViews(std::vector<std::string_view>{strs.begin(),
                                                         strs.end()},
                           separator);
}

/// Get UUID string.
DROGON_EXPORT std::string getUuid(bool lowercase = true);

/// Get the encoded length of base64.
constexpr size_t base64EncodedLength(size_t inLen, bool padded = true)
{
    return padded ? ((inLen + 3 - 1) / 3) * 4 : (inLen * 8 + 6 - 1) / 6;
}

/// Encode the string to base64 format.
/// Supports in-place encoding up to 12 input bytes.
/// To encode more than 12 input bytes, use the `base64EncodeInPlace` overload.
DROGON_EXPORT void base64Encode(const unsigned char *bytesToEncode,
                                size_t inLen,
                                unsigned char *outputBuffer,
                                bool urlSafe = false,
                                bool padded = true);

/// Encode the string to base64 format.
/// Uses minimal dynamic allocation for encoding.
/// TODO: To be implemented
/*DROGON_EXPORT void base64EncodeInPlace(const unsigned char *bytesToEncode,
                                size_t inLen,
                                unsigned char *outputBuffer,
                                bool urlSafe = false,
                                bool padded = true);*/

/// Encode the string to base64 format.
inline std::string base64Encode(const unsigned char *bytesToEncode,
                                size_t inLen,
                                bool urlSafe = false,
                                bool padded = true)
{
    std::string ret(base64EncodedLength(inLen, padded), uint8_t(0));
    base64Encode(
        bytesToEncode, inLen, (unsigned char *)ret.data(), urlSafe, padded);
    return ret;
}

/// Encode the string to base64 format.
inline std::string base64Encode(std::string_view data,
                                bool urlSafe = false,
                                bool padded = true)
{
    return base64Encode((unsigned char *)data.data(),
                        data.size(),
                        urlSafe,
                        padded);
}

/// Encode the string to base64 format with no padding.
inline void base64EncodeUnpadded(const unsigned char *bytesToEncode,
                                 size_t inLen,
                                 unsigned char *outputBuffer,
                                 bool urlSafe = false)
{
    base64Encode(bytesToEncode, inLen, outputBuffer, urlSafe, false);
}

/// Encode the string to base64 format with no padding.
inline std::string base64EncodeUnpadded(const unsigned char *bytesToEncode,
                                        size_t inLen,
                                        bool urlSafe = false)
{
    return base64Encode(bytesToEncode, inLen, urlSafe, false);
}

/// Encode the string to base64 format with no padding.
inline std::string base64EncodeUnpadded(std::string_view data,
                                        bool urlSafe = false)
{
    return base64Encode(data, urlSafe, false);
}

/// Get the decoded length of base64.
constexpr size_t base64DecodedLength(size_t inLen)
{
    return (inLen * 3) / 4;
}

/// Decode the base64 format string.
/// Return the number of bytes written.
DROGON_EXPORT size_t base64Decode(const char *encodedString,
                                  size_t inLen,
                                  unsigned char *outputBuffer);

/// Decode the base64 format string.
inline std::string base64Decode(std::string_view encodedString)
{
    auto inLen = encodedString.size();
    std::string ret(base64DecodedLength(inLen), uint8_t(0));
    ret.resize(
        base64Decode(encodedString.data(), inLen, (unsigned char *)ret.data()));
    return ret;
}

DROGON_EXPORT std::vector<char> base64DecodeToVector(
    std::string_view encodedString);

/// Check if the string need decoding
DROGON_EXPORT bool needUrlDecoding(const char *begin, const char *end);

/// Decode from or encode to the URL format string
DROGON_EXPORT std::string urlDecode(const char *begin, const char *end);

inline std::string urlDecode(const std::string &szToDecode)
{
    auto begin = szToDecode.data();
    return urlDecode(begin, begin + szToDecode.length());
}

inline std::string urlDecode(const std::string_view &szToDecode)
{
    auto begin = szToDecode.data();
    return urlDecode(begin, begin + szToDecode.length());
}

/// Decode the path component of a URL.
/**
 * Unlike urlDecode(), which decodes application/x-www-form-urlencoded data
 * (query strings and form bodies) and so turns a '+' into a space, this only
 * decodes the %XX escapes: in a path a '+' stands for itself (RFC 3986,
 * section 3.3).
 */
DROGON_EXPORT std::string urlDecodePath(const char *begin, const char *end);

inline std::string urlDecodePath(const std::string_view &szToDecode)
{
    auto begin = szToDecode.data();
    return urlDecodePath(begin, begin + szToDecode.length());
}

DROGON_EXPORT std::string urlEncode(const std::string &);

/// Encode like urlEncode(), except that a space becomes "%20" instead of '+',
/// as a '+' in the path component of a URL does not stand for a space.
DROGON_EXPORT std::string urlEncodePath(const std::string &);
DROGON_EXPORT std::string urlEncodeComponent(const std::string &);

/// Get the MD5 digest of a string.
DROGON_EXPORT std::string getMd5(const char *data, const size_t dataLen);

inline std::string getMd5(const std::string &originalString)
{
    return getMd5(originalString.data(), originalString.length());
}

DROGON_EXPORT std::string getSha1(const char *data, const size_t dataLen);

inline std::string getSha1(const std::string &originalString)
{
    return getSha1(originalString.data(), originalString.length());
}

DROGON_EXPORT std::string getSha256(const char *data, const size_t dataLen);

inline std::string getSha256(const std::string &originalString)
{
    return getSha256(originalString.data(), originalString.length());
}

DROGON_EXPORT std::string getSha3(const char *data, const size_t dataLen);

inline std::string getSha3(const std::string &originalString)
{
    return getSha3(originalString.data(), originalString.length());
}

DROGON_EXPORT std::string getBlake2b(const char *data, const size_t dataLen);

inline std::string getBlake2b(const std::string &originalString)
{
    return getBlake2b(originalString.data(), originalString.length());
}

/// Compress or decompress data using gzip lib.
/**
 * @param data the input data
 * @param ndata the input data length
 */
DROGON_EXPORT std::string gzipCompress(const char *data, const size_t ndata);
DROGON_EXPORT std::string gzipDecompress(const char *data, const size_t ndata);

/// Compress or decompress data using brotli lib.
/**
 * @param data the input data
 * @param ndata the input data length
 */
DROGON_EXPORT std::string brotliCompress(const char *data, const size_t ndata);
DROGON_EXPORT std::string brotliDecompress(const char *data,
                                           const size_t ndata);

/// Compress or decompress data using zstd lib.
/**
 * @param data the input data
 * @param ndata the input data length
 * @note zstdDecompress() returns an empty string if the data is not a
 * complete zstd stream, or if a frame needs a window larger than 8 MB, the
 * limit of the zstd content encoding (RFC 9659).
 */
DROGON_EXPORT std::string zstdCompress(const char *data, const size_t ndata);
DROGON_EXPORT std::string zstdDecompress(const char *data, const size_t ndata);

/// Get the http full date string
/**
 * rfc2616-3.3.1
 * Full Date format(RFC 822)
 * like this:
 * @code
   Sun, 06 Nov 1994 08:49:37 GMT
   Wed, 12 Sep 2018 09:22:40 GMT
   @endcode
 */
DROGON_EXPORT char *getHttpFullDate(
    const trantor::Date &date = trantor::Date::now());

DROGON_EXPORT const std::string &getHttpFullDateStr(
    const trantor::Date &date = trantor::Date::now());

DROGON_EXPORT void dateToCustomFormattedString(const std::string &fmtStr,
                                               std::string &str,
                                               const trantor::Date &date);
/// Get the trantor::Date object according to the http full date string
/**
 * Returns trantor::Date(std::numeric_limits<int64_t>::max()) upon failure.
 */
DROGON_EXPORT trantor::Date getHttpDate(const std::string &httpFullDateString);

/// Get a formatted string
DROGON_EXPORT std::string formattedString(const char *format, ...);

/// Recursively create a file system path
/**
 * Return 0 or -1 on success or failure.
 */
DROGON_EXPORT int createPath(const std::string &path);

/**
 * @details Convert a wide string path with arbitrary directory separators
 * to a UTF-8 portable path for use with trantor.
 *
 * This is a helper, mainly for Windows and multi-platform projects.
 *
 * @note On Windows, backslash directory separators are converted to slash to
 * keep portable paths.
 *
 * @remarks On other OSes, backslashes are not converted to slash, since they
 * are valid characters for directory/file names.
 *
 * @param strPath Wide string path.
 *
 * @return std::string UTF-8 path, with slash directory separator.
 */
inline std::string fromWidePath(const std::wstring &strPath)
{
    return trantor::utils::fromWidePath(strPath);
}

/**
 * @details Convert a UTF-8 path with arbitrary directory separator to a wide
 * string path.
 *
 * This is a helper, mainly for Windows and multi-platform projects.
 *
 * @note On Windows, slash directory separators are converted to backslash.
 * Although it accepts both slash and backslash as directory separator in its
 * API, it is better to stick to its standard.

 * @remarks On other OSes, slashes are not converted to backslashes, since they
 * are not interpreted as directory separators and are valid characters for
 * directory/file names.
 *
 * @param strUtf8Path Ascii path considered as being UTF-8.
 *
 * @return std::wstring path with, on windows, standard backslash directory
 * separator to stick to its standard.
 */
inline std::wstring toWidePath(const std::string &strUtf8Path)
{
    return trantor::utils::toWidePath(strUtf8Path);
}

/**
 * @brief Convert a generic (UTF-8) path with to an OS native path.
 * @details This is a helper, mainly for Windows and multi-platform projects.
 *
 * On Windows, slash directory separators are converted to backslash, and a
 * wide string is returned.
 *
 * On other OSes, returns an UTF-8 string _without_ altering the directory
 * separators.
 *
 * @param strPath Wide string or UTF-8 path.
 *
 * @return An OS path, suitable for use with the OS API.
 */
#if defined(_WIN32) && !defined(__MINGW32__)
inline std::wstring toNativePath(const std::string &strPath)
{
    return trantor::utils::toNativePath(strPath);
}

inline const std::wstring &toNativePath(const std::wstring &strPath)
{
    return trantor::utils::toNativePath(strPath);
}
#else   // __WIN32
inline const std::string &toNativePath(const std::string &strPath)
{
    return trantor::utils::toNativePath(strPath);
}

inline std::string toNativePath(const std::wstring &strPath)
{
    return trantor::utils::toNativePath(strPath);
}
#endif  // _WIN32
/**
 * @brief Convert a OS native path (wide string on Windows) to a generic UTF-8
 * path.
 * @details This is a helper, mainly for Windows and multi-platform projects.
 *
 * On Windows, backslash directory separators are converted to slash, and a
 * a UTF-8 string is returned, suitable for libraries that supports UTF-8 paths
 * like OpenSSL or drogon.
 *
 * On other OSes, returns an UTF-8 string without altering the directory
 * separators (backslashes are *NOT* replaced with slashes, since they
 * are valid characters for directory/file names).
 *
 * @param strPath Wide string or UTF-8 path.
 *
 * @return A generic path.
 */
inline const std::string &fromNativePath(const std::string &strPath)
{
    return trantor::utils::fromNativePath(strPath);
}

// Convert on all systems
inline std::string fromNativePath(const std::wstring &strPath)
{
    return trantor::utils::fromNativePath(strPath);
}

/// Replace all occurrences of from to to inplace
/**
 * @param s string to alter
 * @param from string to replace
 * @param to string to replace with
 */
DROGON_EXPORT void replaceAll(std::string &s,
                              const std::string &from,
                              const std::string &to);

/**
 * @brief Generates cryptographically secure random bytes.
 *
 * @param ptr the pointer which the random bytes are stored to
 * @param size number of bytes to generate
 *
 * @return true if generation is successful. False otherwise
 */
DROGON_EXPORT bool secureRandomBytes(void *ptr, size_t size);

/**
 * @brief Generates cryptographically secure random string.
 *
 * @param size number of characters to generate
 *
 * @return the random string
 */
DROGON_EXPORT std::string secureRandomString(size_t size);

template <typename T>
T fromString(const std::string &p) noexcept(false)
{
    if constexpr (std::is_integral<T>::value && std::is_signed<T>::value)
    {
        std::size_t pos;
        auto v = std::stoll(p, &pos);
        // throw if the whole string could not be parsed
        // ("1a" should not return 1)
        if (pos != p.size())
            throw std::invalid_argument("Invalid value");
        if ((v < static_cast<long long>((std::numeric_limits<T>::min)())) ||
            (v > static_cast<long long>((std::numeric_limits<T>::max)())))
            throw std::out_of_range("Value out of range");
        return static_cast<T>(v);
    }
    else if constexpr (std::is_integral<T>::value &&
                       (!std::is_signed<T>::value))
    {
        std::size_t pos;
        auto v = std::stoull(p, &pos);
        // throw if the whole string could not be parsed
        // ("1a" should not return 1)
        if (pos != p.size())
            throw std::invalid_argument("Invalid value");
        if (v >
            static_cast<unsigned long long>((std::numeric_limits<T>::max)()))
            throw std::out_of_range("Value out of range");
        return static_cast<T>(v);
    }
    else if constexpr (std::is_floating_point<T>::value)
    {
        std::size_t pos;
        auto v = std::stold(p, &pos);
        // throw if the whole string could not be parsed
        // ("1a" should not return 1)
        if (pos != p.size())
            throw std::invalid_argument("Invalid value");
        if ((v <
             static_cast<long double>((std::numeric_limits<T>::lowest)())) ||
            (v > static_cast<long double>((std::numeric_limits<T>::max)())))
            throw std::out_of_range("Value out of range");
        return static_cast<T>(v);
    }
    else if constexpr (internal::CanConvertFromStringStream<T>::value)
    {
        T value{};
        if (!p.empty())
        {
            std::stringstream ss(p);
            // must except in case of invalid value, not return a default value
            // (else it returns 0 for integers if the string is empty or
            // non-numeric)
            ss.exceptions(std::ios_base::failbit);
            ss >> value;
            // throw if the whole string could not be parsed
            // ("1a" should not return 1)
            if (!ss.eof())
                throw std::runtime_error("Bad type conversion");
        }
        return value;
    }
    else
    {
        throw std::runtime_error("Bad type conversion");
    }
}

template <>
inline std::string fromString<std::string>(const std::string &p) noexcept(false)
{
    return p;
}

template <>
inline bool fromString<bool>(const std::string &p) noexcept(false)
{
    if (!p.empty() && std::all_of(p.begin(), p.end(), [](unsigned char c) {
            return std::isdigit(c);
        }))
        return (std::stoll(p) != 0);
    std::string l{p};
    std::transform(p.begin(), p.end(), l.begin(), [](unsigned char c) {
        return (char)tolower(c);
    });
    if (l == "true")
    {
        return true;
    }
    else if (l == "false")
    {
        return false;
    }
    throw std::runtime_error("Can't convert from string '" + p + "' to bool");
}

DROGON_EXPORT bool supportsTls() noexcept;

namespace internal
{
DROGON_EXPORT extern const size_t fixedRandomNumber;

struct SafeStringHash
{
    size_t operator()(const std::string &str) const
    {
        const size_t A = 6665339;
        const size_t B = 2534641;
        size_t h = fixedRandomNumber;
        for (char ch : str)
            h = (h * A) ^ (ch * B);
        return h;
    }
};
}  // namespace internal
}  // namespace utils

template <typename T>
using SafeStringMap =
    std::unordered_map<std::string, T, utils::internal::SafeStringHash>;
}  // namespace drogon

namespace trantor
{
inline LogStream &operator<<(LogStream &ls, const std::string_view &v)
{
    if (!v.empty())
        ls.append(v.data(), v.length());
    return ls;
}

inline LogStream &operator<<(LogStream &ls, const std::filesystem::path &p)
{
    return ls << p.string();
}
}  // namespace trantor

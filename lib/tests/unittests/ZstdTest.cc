#include <drogon/utils/Utilities.h>
#include <drogon/drogon_test.h>
#include <string>
#include <iostream>
using namespace drogon::utils;

DROGON_TEST(ZstdTest)
{
    SUBSECTION(emptyText)
    {
        std::string source;
        auto compressed = zstdCompress(source.data(), source.length());
        CHECK(compressed.empty());
        auto decompressed =
            zstdDecompress(compressed.data(), compressed.length());
        CHECK(decompressed.empty());
    }

    SUBSECTION(shortText)
    {
        std::string source{"123中文顶替要枯械"};
        auto compressed = zstdCompress(source.data(), source.length());
        CHECK(!compressed.empty());
        auto decompressed =
            zstdDecompress(compressed.data(), compressed.length());
        CHECK(source == decompressed);
    }

    SUBSECTION(longText)
    {
        // Longer than one output block of the decoder
        std::string source;
        for (size_t i = 0; i < 100000; i++)
        {
            source.append(std::to_string(i));
        }
        auto compressed = zstdCompress(source.data(), source.length());
        CHECK(compressed.length() < source.length());
        auto decompressed =
            zstdDecompress(compressed.data(), compressed.length());
        CHECK(source == decompressed);
    }

    SUBSECTION(repeatedText)
    {
        // A small input that expands to many output blocks
        std::string source(4 * 1024 * 1024, 'a');
        auto compressed = zstdCompress(source.data(), source.length());
        CHECK(compressed.length() < 1024);
        auto decompressed =
            zstdDecompress(compressed.data(), compressed.length());
        CHECK(source == decompressed);
    }

    SUBSECTION(concatenatedFrames)
    {
        std::string first{"first frame, "};
        std::string second{"second frame"};
        auto compressed = zstdCompress(first.data(), first.length()) +
                          zstdCompress(second.data(), second.length());
        auto decompressed =
            zstdDecompress(compressed.data(), compressed.length());
        CHECK(decompressed == first + second);
    }

    SUBSECTION(truncatedData)
    {
        std::string source;
        for (size_t i = 0; i < 1000; i++)
        {
            source.append(std::to_string(i));
        }
        auto compressed = zstdCompress(source.data(), source.length());
        REQUIRE(compressed.length() > 8);
        auto decompressed =
            zstdDecompress(compressed.data(), compressed.length() / 2);
        CHECK(decompressed.empty());
        decompressed =
            zstdDecompress(compressed.data(), compressed.length() - 1);
        CHECK(decompressed.empty());
    }

    SUBSECTION(invalidData)
    {
        std::string garbage{"this is not a zstd frame"};
        auto decompressed = zstdDecompress(garbage.data(), garbage.length());
        CHECK(decompressed.empty());
    }
}

#include <hex/test/tests.hpp>
#include <hex/api/content_registry/pattern_language.hpp>
#include <hex/helpers/logger.hpp>

#include <pl/pattern_language.hpp>

#include <fmt/format.h>

#include <algorithm>
#include <string>
#include <vector>

using namespace hex;

namespace {

    /**
     * @brief What one call of builtin::hex::dec::dcl_decompress gave
     */
    struct DclResult {
        bool ran = false;
        u64 bytesRead = 0;
        std::string output;
    };

    /**
     * @brief Runs builtin::hex::dec::dcl_decompress through the pattern language, the same way a pattern calls it
     * @param input The compressed data
     * @return The input bytes it read and the bytes it wrote to the section
     */
    DclResult dclDecompress(const std::vector<u8> &input) {
        pl::PatternLanguage runtime;
        ContentRegistry::PatternLanguage::configureRuntime(runtime, nullptr);
        runtime.setDataSource(0x00, input.size(), [&input](u64 offset, u8 *buffer, size_t size) {
            const auto start = std::min<u64>(offset, input.size());
            const auto end = std::min<u64>(offset + size, input.size());
            std::copy(input.begin() + start, input.begin() + end, buffer);
        });

        const auto code = fmt::format(R"(
            u8 input[{}] @ 0x00;
            u64 sectionId out;
            u64 bytesRead out;
            sectionId = builtin::std::mem::create_section("dcl");
            bytesRead = builtin::hex::dec::dcl_decompress(input, sectionId);
        )", input.size());

        DclResult result;
        if (runtime.executeString(code) != 0) {
            for (const auto &error : runtime.getCompileErrors())
                log::error("{}", error.format());
            if (const auto &error = runtime.getEvalError(); error.has_value())
                log::error("{}:{} {}", error->line, error->column, error->message);

            return result;
        }

        const auto outVariables = runtime.getOutVariables();
        const auto &section = runtime.getSection(u64(outVariables.at("sectionId").toUnsigned()));

        result.ran = true;
        result.bytesRead = u64(outVariables.at("bytesRead").toUnsigned());
        result.output = std::string(section.begin(), section.end());

        return result;
    }

    /**
     * @brief The output of the CodedLiterals stream
     */
    std::string codedLiteralsOutput() {
        std::string result;
        for (int i = 0; i < 51; i += 1)
            result += "ab";

        return result + "c" + "ab" + "babab";
    }

}

TEST_SEQUENCE("DCL/Reference") {
    INIT_PLUGIN("Decompressing");

    // The example from blast.c in zlib's contrib folder, plus one byte after the end code.
    const auto result = dclDecompress({ 0x00, 0x04, 0x82, 0x24, 0x25, 0x8F, 0x80, 0x7F, 0x55 });
    TEST_ASSERT(result.ran);
    TEST_ASSERT(result.output == "AIAIAIAIAIAIA", "output: {}", result.output);
    TEST_ASSERT(result.bytesRead == 8, "bytesRead: {}", result.bytesRead);

    TEST_SUCCESS();
};

TEST_SEQUENCE("DCL/CodedLiterals") {
    INIT_PLUGIN("Decompressing");

    // Coded literals with a 4 KiB dictionary: "ab", a copy of 100 at distance 2, "c", a copy of 2 at distance 3, and a copy of 5 at distance 90.
    const auto result = dclDecompress({ 0x01, 0x06, 0x0E, 0x33, 0xC8, 0x1D, 0x30, 0x76, 0xBB, 0xB3, 0x80, 0x7F });
    TEST_ASSERT(result.ran);
    TEST_ASSERT(result.output == codedLiteralsOutput(), "output: {}", result.output);
    TEST_ASSERT(result.bytesRead == 12, "bytesRead: {}", result.bytesRead);

    TEST_SUCCESS();
};

TEST_SEQUENCE("DCL/Truncated") {
    INIT_PLUGIN("Decompressing");

    // The CodedLiterals stream without its last three bytes keeps what it decoded before the end.
    const auto result = dclDecompress({ 0x01, 0x06, 0x0E, 0x33, 0xC8, 0x1D, 0x30, 0x76, 0xBB });
    TEST_ASSERT(result.ran);
    TEST_ASSERT(result.output == codedLiteralsOutput().substr(0, 105), "output: {}", result.output);
    TEST_ASSERT(result.bytesRead == 9, "bytesRead: {}", result.bytesRead);

    TEST_SUCCESS();
};

TEST_SEQUENCE("DCL/DistanceTooFar") {
    INIT_PLUGIN("Decompressing");

    // "a", then a copy from 5 bytes back, which is before the start of the output.
    const auto result = dclDecompress({ 0x00, 0x04, 0xC2, 0x3E, 0xD1, 0x0B, 0xF8, 0x07 });
    TEST_ASSERT(result.ran);
    TEST_ASSERT(result.output == "a", "output: {}", result.output);
    TEST_ASSERT(result.bytesRead == 5, "bytesRead: {}", result.bytesRead);

    TEST_SUCCESS();
};

TEST_SEQUENCE("DCL/InvalidHeader") {
    INIT_PLUGIN("Decompressing");

    // A literal mode other than 0 or 1, a dictionary size other than 4 to 6, and a header cut short.
    for (const auto &input : { std::vector<u8>{ 0x02, 0x04 }, std::vector<u8>{ 0x00, 0x07 }, std::vector<u8>{ 0x00 } }) {
        const auto result = dclDecompress(input);
        TEST_ASSERT(result.ran);
        TEST_ASSERT(result.output.empty(), "output: {}", result.output);
        TEST_ASSERT(result.bytesRead == 0, "bytesRead: {}", result.bytesRead);
    }

    TEST_SUCCESS();
};

#pragma once

#include <hex/helpers/unicode.hpp>
#include <hex/helpers/utils.hpp>

namespace hex::plugin::builtin {

    inline std::vector<u8> encodeSearchSequence(const std::string &sequence, std::optional<std::endian> utf16Endian) {
        auto input = hex::decodeByteString(sequence).value_or(std::vector<u8>{});
        if (input.empty() || !utf16Endian)
            return input;

        const std::string_view text(reinterpret_cast<const char *>(input.data()), input.size());
        return hex::encodeUtf16(text, *utf16Endian).value_or(std::vector<u8>{});
    }

}

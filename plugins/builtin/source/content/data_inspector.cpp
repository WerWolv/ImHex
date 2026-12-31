#include <algorithm>
#include <hex/api/imhex_api/provider.hpp>
#include <hex/api/imhex_api/hex_editor.hpp>
#include <hex/api/content_registry/data_inspector.hpp>
#include <hex/api/content_registry/pattern_language.hpp>
#include <hex/api/events/events_interaction.hpp>
#include <hex/providers/provider_data.hpp>

#include <hex/helpers/utils.hpp>
#include <hex/helpers/crypto.hpp>

#include <hex/helpers/fmt.hpp>
#include <wolv/types.hpp>
#include <fmt/chrono.h>

#include <hex/providers/provider.hpp>

#include <cctype>
#include <cstring>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <span>
#include <string>

#include <pl/pattern_language.hpp>
#include <pl/core/evaluator.hpp>
#include <wolv/utils/lock.hpp>

#include <imgui_internal.h>
#include <fonts/vscode_icons.hpp>
#include <hex/helpers/default_paths.hpp>
#include <hex/helpers/encoding_file.hpp>
#include <hex/helpers/string_codec.hpp>
#include <hex/helpers/logger.hpp>
#include <hex/ui/imgui_imhex_extensions.h>
#include <content/helpers/popup_encoding_chooser.hpp>
#include <hex/helpers/unicode.hpp>
#include <content/helpers/decoded_string.hpp>

namespace hex::plugin::builtin {

    using Style = ContentRegistry::DataInspector::NumberDisplayStyle;

    struct GUID {
        u32 data1;
        u16 data2;
        u16 data3;
        u8 data4[8];
    };

    template<std::unsigned_integral T, size_t Size = sizeof(T)>
    static ContentRegistry::DataInspector::impl::EditingFunction stringToUnsigned() requires(sizeof(T) <= sizeof(u64)) {
        return ContentRegistry::DataInspector::EditWidget::TextInput([](const std::string &value, std::endian endian) -> std::optional<std::vector<u8>> {
            const auto result = wolv::util::from_chars<u64>(value).value_or(0);
             if (result > std::numeric_limits<T>::max()) return {};

             std::vector<u8> bytes(Size, 0x00);
             std::memcpy(bytes.data(), &result, bytes.size());

             if (endian != std::endian::native)
                 std::ranges::reverse(bytes);

             return bytes;
        });
    }

    template<std::signed_integral T, size_t Size = sizeof(T)>
    static ContentRegistry::DataInspector::impl::EditingFunction stringToSigned() requires(sizeof(T) <= sizeof(u64)) {
        return ContentRegistry::DataInspector::EditWidget::TextInput([](const std::string &value, std::endian endian) -> std::optional<std::vector<u8>> {
            const auto result = wolv::util::from_chars<i64>(value).value_or(0);
            if (result > std::numeric_limits<T>::max() || result < std::numeric_limits<T>::min()) return {};

            std::vector<u8> bytes(Size, 0x00);
            std::memcpy(bytes.data(), &result, bytes.size());

            if (endian != std::endian::native)
                std::ranges::reverse(bytes);

            return bytes;
        });
    }

    template<std::floating_point T>
    static ContentRegistry::DataInspector::impl::EditingFunction stringToFloat() requires(sizeof(T) <= sizeof(long double)) {
        return ContentRegistry::DataInspector::EditWidget::TextInput([](const std::string &value, std::endian endian) -> std::optional<std::vector<u8>> {
            const T result = wolv::util::from_chars<double>(value).value_or(0);

            std::vector<u8> bytes(sizeof(T), 0x00);
            std::memcpy(bytes.data(), &result, bytes.size());

            if (endian != std::endian::native)
                std::ranges::reverse(bytes);

            return bytes;
        });
    }

    template<std::integral T, size_t Size = sizeof(T)>
    static ContentRegistry::DataInspector::impl::EditingFunction stringToInteger() requires(sizeof(T) <= sizeof(u64)) {
        if constexpr (std::unsigned_integral<T>)
            return stringToUnsigned<T, Size>();
        else if constexpr (std::signed_integral<T>)
            return stringToSigned<T, Size>();
        else
            static_assert("Unsupported type for stringToInteger");
    }

    template<std::unsigned_integral T, size_t Size = sizeof(T)>
    static T bufferToInteger(const std::vector<u8> &buffer, std::endian endian) {
        T value = 0x00;
        std::memcpy(&value, buffer.data(), std::min(sizeof(T), Size));

        return hex::changeEndianness(value, Size, endian);
    }

    template<std::signed_integral T, size_t Size = sizeof(T)>
    static T bufferToInteger(const std::vector<u8> &buffer, std::endian endian) {
        T value = 0x00;
        std::memcpy(&value, buffer.data(), std::min(sizeof(T), Size));
        value = hex::changeEndianness(value, Size, endian);
        if constexpr (Size != sizeof(T))
            value = T(hex::signExtend(Size * 8, value));

        return value;
    }

    template<std::integral T, size_t Size = sizeof(T)>
    static std::string bufferToIntegerString(const std::vector<u8> &buffer, std::endian endian, Style style) requires(sizeof(T) <= sizeof(u64)) {
        if (buffer.size() < Size)
            return { };

        const auto formatString = (style == Style::Decimal) ? "{0:d}" : ((style == Style::Hexadecimal) ? fmt::format("0x{{0:0{}X}}", Size * 2) : fmt::format("0o{{0:0{}o}}", Size * 3));
        return fmt::format(fmt::runtime(formatString), bufferToInteger<T, Size>(buffer, endian));
    }

    template<std::integral T, size_t Size = sizeof(T)>
    static std::string integerToString(const std::vector<u8> &buffer, std::endian endian, Style style) requires(sizeof(T) <= sizeof(u64)) {
        if constexpr (std::integral<T>)
            return bufferToIntegerString<T, Size>(buffer, endian, style);
        else
            return {};
    }

    template<typename T, size_t Size = sizeof(T), typename Func = void>
    static hex::ContentRegistry::DataInspector::impl::GeneratorFunction drawString(Func func) {
        return [func](const std::vector<u8> &buffer, std::endian endian, Style style) {
            return [buffer, endian, value = func(buffer, endian, style)]() -> std::string {
                ContentRegistry::DataInspector::drawMenuItems([&] {
                    if (ImGui::MenuItemEx("hex.builtin.inspector.jump_to_address"_lang, ICON_VS_DEBUG_STEP_OUT)) {
                        auto address = bufferToInteger<T, Size>(buffer, endian);
                        if (address >= 0) {
                            ImHexApi::HexEditor::setSelection(Region { .address=u64(address), .size=sizeof(u8) });
                        }
                    }
                });

                ImGui::TextUnformatted(value.c_str());

                return value;
            };
        };

    }

    /**
     * @brief Guards s_patternEndian and s_evaluatedProvider
     * @note The main thread writes both, and the inspector's background task reads them
     */
    static std::mutex s_patternEndianMutex;

    /**
     * @brief The byte order that the last pattern run on each provider declared with #pragma endian
     */
    static std::map<const prv::Provider *, std::endian> s_patternEndian;

    /**
     * @brief The provider that the last pattern run started on
     */
    static const prv::Provider *s_evaluatedProvider = nullptr;

    /**
     * @brief Checks if pattern code declares its byte order
     * @param code The pattern code
     * @return True if the code has a #pragma endian
     */
    static bool declaresEndian(const std::string &code) {
        // Reading the pragmas only runs the lexer, so the runtime needs no provider and no std library.
        pl::PatternLanguage runtime(false);

        return runtime.getPragmaValues(code).contains("endian");
    }

    /**
     * @brief Keeps the byte order that the last pattern run declared, for the provider it ran on
     * @param code The code of the pattern run
     */
    static void updatePatternEndian(const std::string &code) {
        // Without #pragma endian, the default order is not a choice, so the inspector's own setting stays.
        const bool declared = declaresEndian(code);

        // Busy means a newer evaluation or another task holds the runtime; the cached order then waits for the next run.
        if (TRY_LOCK(ContentRegistry::PatternLanguage::getRuntimeLock())) {
            auto &runtime = ContentRegistry::PatternLanguage::getRuntime();

            std::scoped_lock lock(s_patternEndianMutex);
            if (s_evaluatedProvider == nullptr)
                return;

            if (declared && runtime.arePatternsValid() && !runtime.getPatterns().empty())
                s_patternEndian[s_evaluatedProvider] = runtime.getInternals().evaluator->getDefaultEndian();
            else
                s_patternEndian.erase(s_evaluatedProvider);
        }
    }

    /**
     * @brief Gives the byte order of the UTF-16 and UTF-32 rows
     * @param fallback The inspector's own byte order setting
     * @return The order the pattern declares with #pragma endian, or else the fallback
     */
    static std::endian unicodeEndian(std::endian fallback) {
        const auto provider = ImHexApi::Provider::get();

        std::scoped_lock lock(s_patternEndianMutex);
        if (const auto it = s_patternEndian.find(provider); it != s_patternEndian.end())
            return it->second;

        return fallback;
    }

    // clang-format off
    void registerDataInspectorEntries() {
        // Every caller of the evaluation runs it on the selected provider.
        EventPatternEvaluating::subscribe([] {
            std::scoped_lock lock(s_patternEndianMutex);
            s_evaluatedProvider = ImHexApi::Provider::get();
        });

        EventPatternExecuted::subscribe([](const std::string &code) {
            updatePatternEndian(code);
        });

        EventProviderDeleted::subscribe([](prv::Provider *provider) {
            std::scoped_lock lock(s_patternEndianMutex);
            s_patternEndian.erase(provider);
            if (s_evaluatedProvider == provider)
                s_evaluatedProvider = nullptr;
        });

        ContentRegistry::DataInspector::add("hex.builtin.inspector.binary"_unlocalized, sizeof(u8),
            [](auto buffer, auto endian, auto style) {
                std::ignore = endian;
                std::ignore = style;

                std::string binary = fmt::format("0b{:08b}", buffer[0]);

                return [binary] {
                    ImGui::TextUnformatted(binary.c_str());
                    return binary;
                };
            },
            ContentRegistry::DataInspector::EditWidget::TextInput([](const std::string &value, std::endian endian) -> std::optional<std::vector<u8>> {
                std::ignore = endian;

                std::string binary = value;
                if (binary.starts_with("0b"))
                    binary = binary.substr(2);

                if (binary.size() > 8) return { };

                if (auto result = hex::parseBinaryString(binary); result.has_value())
                    return std::vector<u8>{ result.value() };
                else
                    return { };
            })
        );



        ContentRegistry::DataInspector::add("hex.builtin.inspector.u8"_unlocalized, sizeof(u8),
            drawString<u8>(integerToString<u8>),
            stringToInteger<u8>()
        );

        ContentRegistry::DataInspector::add("hex.builtin.inspector.i8"_unlocalized, sizeof(i8),
            drawString<i8>(integerToString<i8>),
            stringToInteger<i8>()
        );

        ContentRegistry::DataInspector::add("hex.builtin.inspector.u16"_unlocalized, sizeof(u16),
            drawString<u16>(integerToString<u16>),
            stringToInteger<u16>()
        );

        ContentRegistry::DataInspector::add("hex.builtin.inspector.i16"_unlocalized, sizeof(i16),
            drawString<i16>(integerToString<i16>),
            stringToInteger<i16>()
        );

        ContentRegistry::DataInspector::add("hex.builtin.inspector.u24"_unlocalized, 3,
            drawString<u32, 3>(integerToString<u32, 3>),
            stringToInteger<u32, 3>()
        );

        ContentRegistry::DataInspector::add("hex.builtin.inspector.i24"_unlocalized, 3,
            drawString<i32, 3>(integerToString<i32, 3>),
            stringToInteger<i32, 3>()
        );

        ContentRegistry::DataInspector::add("hex.builtin.inspector.u32"_unlocalized, sizeof(u32),
            drawString<u32>(integerToString<u32>),
            stringToInteger<u32>()
        );

        ContentRegistry::DataInspector::add("hex.builtin.inspector.i32"_unlocalized, sizeof(i32),
            drawString<i32>(integerToString<i32>),
            stringToInteger<i32>()
        );

        ContentRegistry::DataInspector::add("hex.builtin.inspector.u48"_unlocalized, 6,
            drawString<u64, 6>(integerToString<u64, 6>),
            stringToInteger<u64, 6>()
        );

        ContentRegistry::DataInspector::add("hex.builtin.inspector.i48"_unlocalized, 6,
            drawString<i64, 6>(integerToString<i64, 6>),
            stringToInteger<i64, 6>()
        );

        ContentRegistry::DataInspector::add("hex.builtin.inspector.u64"_unlocalized, sizeof(u64),
            drawString<u64>(integerToString<u64>),
            stringToInteger<u64>()
        );

        ContentRegistry::DataInspector::add("hex.builtin.inspector.i64"_unlocalized, sizeof(i64),
            drawString<i64>(integerToString<i64>),
            stringToInteger<i64>()
        );

        ContentRegistry::DataInspector::add("hex.builtin.inspector.float16"_unlocalized, sizeof(u16),
            [](auto buffer, auto endian, auto style) {
                u16 result = 0;
                std::memcpy(&result, buffer.data(), sizeof(u16));

                const auto formatString = style == Style::Hexadecimal ? "{0:a}" : "{0:G}";

                auto value = fmt::format(fmt::runtime(formatString), customFloatToFloat32<5, 10>(hex::changeEndianness(result, endian)));

                return [value] { ImGui::TextUnformatted(value.c_str()); return value; };
            }
        );

        ContentRegistry::DataInspector::add("hex.builtin.inspector.float"_unlocalized, sizeof(float),
            [](auto buffer, auto endian, auto style) {
                float result = 0;
                std::memcpy(&result, buffer.data(), sizeof(float));

                const auto formatString = style == Style::Hexadecimal ? "{0:a}" : "{0:G}";

                auto value = fmt::format(fmt::runtime(formatString), hex::changeEndianness(result, endian));
                return [value] { ImGui::TextUnformatted(value.c_str()); return value; };
            },
            stringToFloat<float>()
        );

        ContentRegistry::DataInspector::add("hex.builtin.inspector.double"_unlocalized, sizeof(double),
            [](auto buffer, auto endian, auto style) {
                double result = 0;
                std::memcpy(&result, buffer.data(), sizeof(double));

                const auto formatString = style == Style::Hexadecimal ? "{0:a}" : "{0:G}";

                auto value = fmt::format(fmt::runtime(formatString), hex::changeEndianness(result, endian));
                return [value] { ImGui::TextUnformatted(value.c_str()); return value; };
            },
            stringToFloat<double>()
        );

        ContentRegistry::DataInspector::add("hex.builtin.inspector.long_double"_unlocalized, sizeof(long double),
            [](auto buffer, auto endian, auto style) {
                long double result = 0;
                std::memcpy(&result, buffer.data(), sizeof(long double));

                const auto formatString = style == Style::Hexadecimal ? "{0:a}" : "{0:G}";

                auto value = fmt::format(fmt::runtime(formatString), hex::changeEndianness(result, endian));
                return [value] { ImGui::TextUnformatted(value.c_str()); return value; };
            },
            stringToFloat<long double>()
        );

        ContentRegistry::DataInspector::add("hex.builtin.inspector.bfloat16"_unlocalized, sizeof(u16),
            [](auto buffer, auto endian, auto style) {
                u16 result = 0;
                std::memcpy(&result, buffer.data(), sizeof(u16));

                const auto formatString = style == Style::Hexadecimal ? "{0:a}" : "{0:G}";

                auto value = fmt::format(fmt::runtime(formatString), customFloatToFloat32<8, 7>(hex::changeEndianness(result, endian)));

                return [value] { ImGui::TextUnformatted(value.c_str()); return value; };
            }
        );

        ContentRegistry::DataInspector::add("hex.builtin.inspector.fp24"_unlocalized, 3,
            [](auto buffer, auto endian, auto style) {
                u32 result = 0;
                std::memcpy(&result, buffer.data(), 3);

                const auto formatString = style == Style::Hexadecimal ? "{0:a}" : "{0:G}";

                auto value = fmt::format(fmt::runtime(formatString), customFloatToFloat32<7, 16>(hex::changeEndianness(result, endian)));

                return [value] { ImGui::TextUnformatted(value.c_str()); return value; };
            }
        );

        ContentRegistry::DataInspector::add("hex.builtin.inspector.fixed_point"_unlocalized, 1, [totalBits = 16, fractionBits = 8](const std::vector<u8> &, std::endian endian, Style style) mutable {
            std::string value;

            auto provider = ImHexApi::Provider::get();
            const auto currSelection = ImHexApi::HexEditor::getSelection();
            const u32 sizeBytes = (totalBits + 7) / 8;
            if (currSelection.has_value() && currSelection->getStartAddress() <= provider->getActualSize() - sizeBytes) {
                u64 fixedPointValue = 0x00;
                provider->read(currSelection->address, &fixedPointValue, std::min<size_t>(sizeBytes, sizeof(fixedPointValue)));

                fixedPointValue = changeEndianness(fixedPointValue, sizeBytes, endian);
                fixedPointValue &= u64(hex::bitmask(totalBits));

                const auto formatString = style == Style::Hexadecimal ? "{0:a}" : "{0:G}";
                value = fmt::format(fmt::runtime(formatString), double(fixedPointValue) / double(1ULL << fractionBits));
            } else {
                value = "???";
            }

            return [&, value, totalBitsCopy = totalBits, fractionBitsCopy = fractionBits]() mutable -> std::string {
                ContentRegistry::DataInspector::drawMenuItems([&] {
                    ImGui::SliderInt("##total_bits", &totalBits, 1, 64, fmt::format("hex.builtin.inspector.fixed_point.total"_lang, totalBits).c_str(), ImGuiSliderFlags_AlwaysClamp);
                    ImGui::SliderInt("##fractional_bits", &fractionBits, 0, totalBits - 1, fmt::format("hex.builtin.inspector.fixed_point.fraction"_lang, fractionBits).c_str(), ImGuiSliderFlags_AlwaysClamp);

                    if (fractionBits >= totalBits) {
                        fractionBits = totalBits - 1;
                    }
                });

                ImGui::TextUnformatted(value.c_str());
                ImGui::SameLine();
                ImGui::TextDisabled("(fp%d.%d)", totalBitsCopy - fractionBitsCopy, fractionBitsCopy);

                return value;
            };
        });

        ContentRegistry::DataInspector::add("hex.builtin.inspector.sleb128"_unlocalized, 1, (16 * 8 / 7) + 1,
            [](auto buffer, auto endian, auto style) {
                std::ignore = endian;

                auto formatString = (style == Style::Decimal) ? "{0}{1:d}" : ((style == Style::Hexadecimal) ? "{0}0x{1:X}" : "{0}0o{1:o}");

                auto number   = hex::crypt::decodeSleb128(buffer);
                bool negative = number < 0;
                auto value    = fmt::format(fmt::runtime(formatString), negative ? "-" : "", negative ? -number : number);

                return [value] { ImGui::TextUnformatted(value.c_str()); return value; };
            },
            ContentRegistry::DataInspector::EditWidget::TextInput([](const std::string &value, std::endian endian) -> std::optional<std::vector<u8>> {
                std::ignore = endian;

                return hex::crypt::encodeSleb128(wolv::util::from_chars<i64>(value).value_or(0));
            })
        );

        ContentRegistry::DataInspector::add("hex.builtin.inspector.uleb128"_unlocalized, 1, (sizeof(u128) * 8 / 7) + 1,
            [](auto buffer, auto endian, auto style) {
                std::ignore = endian;

                auto formatString = (style == Style::Decimal) ? "{0:d}" : ((style == Style::Hexadecimal) ? "0x{0:X}" : "0o{0:o}");

                auto value = fmt::format(fmt::runtime(formatString), hex::crypt::decodeUleb128(buffer));

                return [value] { ImGui::TextUnformatted(value.c_str()); return value; };
            },
            ContentRegistry::DataInspector::EditWidget::TextInput([](const std::string &value, std::endian endian) -> std::optional<std::vector<u8>> {
                std::ignore = endian;

                return hex::crypt::encodeUleb128(wolv::util::from_chars<u64>(value).value_or(0));
            })
        );

        ContentRegistry::DataInspector::add("hex.builtin.inspector.bool"_unlocalized, sizeof(bool),
            [](auto buffer, auto endian, auto style) {
                std::ignore = endian;
                std::ignore = style;

                std::string value = [buffer] {
                    switch (buffer[0]) {
                        case false:
                            return "false";
                        case true:
                            return "true";
                        default:
                            return "Invalid";
                    }
                }();

                return [value] { ImGui::TextUnformatted(value.c_str()); return value; };
            }
        );

        ContentRegistry::DataInspector::add("hex.builtin.inspector.ascii"_unlocalized, sizeof(char8_t),
            [](auto buffer, auto endian, auto style) {
                std::ignore = endian;
                std::ignore = style;

                auto value = makePrintable(*reinterpret_cast<char8_t *>(buffer.data()));
                return [value] { ImGuiExt::TextFormatted("'{0}'", value.c_str()); return value; };
            },
            ContentRegistry::DataInspector::EditWidget::TextInput([](const std::string &value, std::endian endian) -> std::optional<std::vector<u8>> {
                std::ignore = endian;

                if (value.length() > 1) return { };

                return std::vector<u8>{ u8(value[0]) };
            })
        );

        ContentRegistry::DataInspector::add("hex.builtin.inspector.wide"_unlocalized, sizeof(wchar_t),
            [](auto buffer, auto endian, auto style) {
                std::ignore = style;

                wchar_t wideChar = '\x00';
                std::memcpy(&wideChar, buffer.data(), std::min(sizeof(wchar_t), buffer.size()));

                auto c = hex::changeEndianness(wideChar, endian);

                auto value = fmt::format("{0}", c <= 255 ? makePrintable(c) : wolv::util::wstringToUtf8(std::wstring(&c, 1)).value_or("???"));
                return [value] { ImGuiExt::TextFormatted("L'{0}'", value.c_str()); return value; };
            },
            ContentRegistry::DataInspector::EditWidget::TextInput([](const std::string &value, std::endian endian) -> std::optional<std::vector<u8>> {
                std::vector<u8> bytes;
                auto wideString = wolv::util::utf8ToWstring(value);
				if (!wideString.has_value())
				    return bytes;

				bytes.resize(wideString->size() * sizeof(wchar_t));
				std::memcpy(bytes.data(), wideString->data(), bytes.size());

                if (endian != std::endian::native)
                    std::ranges::reverse(bytes);

                return bytes;
            })
        );

        ContentRegistry::DataInspector::add("hex.builtin.inspector.char16"_unlocalized, sizeof(char16_t),
            [](auto buffer, auto endian, auto style) {
                std::ignore = style;

                char16_t wideChar = '\x00';
                std::memcpy(&wideChar, buffer.data(), std::min(sizeof(char16_t), buffer.size()));

                auto c = hex::changeEndianness(wideChar, endian);

                auto value = fmt::format("{0}", c <= 255 ? makePrintable(c) : wolv::util::utf16ToUtf8(std::u16string(&c, 1)).value_or("???"));
                return [value] { ImGuiExt::TextFormatted("u'{0}'", value.c_str()); return value; };
            },
            ContentRegistry::DataInspector::EditWidget::TextInput([](const std::string &value, std::endian endian) -> std::optional<std::vector<u8>> {
                std::vector<u8> bytes;
                auto wideString = wolv::util::utf8ToUtf16(value);
                if (!wideString.has_value())
                    return bytes;

                bytes.resize(wideString->size() * sizeof(char16_t));
                std::memcpy(bytes.data(), wideString->data(), bytes.size());

                if (endian != std::endian::native)
                    std::ranges::reverse(bytes);

                return bytes;
            })
        );

        ContentRegistry::DataInspector::add("hex.builtin.inspector.char32"_unlocalized, sizeof(char32_t),
            [](auto buffer, auto endian, auto style) {
                std::ignore = style;

                char32_t wideChar = '\x00';
                std::memcpy(&wideChar, buffer.data(), std::min(sizeof(char32_t), buffer.size()));

                auto c = hex::changeEndianness(wideChar, endian);

                auto value = fmt::format("{0}", c <= 255 ? makePrintable(c) : wolv::util::utf32ToUtf8(std::u32string(&c, 1)).value_or("???"));
                return [value] { ImGuiExt::TextFormatted("U'{0}'", value.c_str()); return value; };
            },
            ContentRegistry::DataInspector::EditWidget::TextInput([](const std::string &value, std::endian endian) -> std::optional<std::vector<u8>> {
                std::vector<u8> bytes;
                auto wideString = wolv::util::utf8ToUtf32(value);
                if (!wideString.has_value())
                    return bytes;

                bytes.resize(wideString->size() * sizeof(char32_t));
                std::memcpy(bytes.data(), wideString->data(), bytes.size());

                if (endian != std::endian::native)
                    std::ranges::reverse(bytes);

                return bytes;
            })
        );

        // A multi-byte encoding names its byte order from unicodeEndian(); UTF-8 has none, so both names match.
        const auto addCodePointRow = [](const UnlocalizedString &unlocalizedName, std::string_view littleEncodingName, std::string_view bigEncodingName, size_t codeUnitSize, size_t maxSize) {
            const auto encodingNameFor = [littleEncodingName, bigEncodingName](std::endian endian) {
                return unicodeEndian(endian) == std::endian::big ? bigEncodingName : littleEncodingName;
            };

            ContentRegistry::DataInspector::add(unlocalizedName, codeUnitSize, maxSize,
                [encodingNameFor](auto buffer, auto endian, auto style) {
                    std::ignore = style;

                    const auto value = formatCodePoint(encodingNameFor(endian), buffer);

                    return [value] {
                        if (value.has_value())
                            ImGui::TextUnformatted(value->c_str());
                        else
                            ImGuiExt::TextFormattedDisabled("hex.builtin.inspector.invalid"_lang);

                        return value.value_or("hex.builtin.inspector.invalid"_lang.get());
                    };
                },
                std::nullopt,
                [encodingNameFor, codeUnitSize](const std::vector<u8> &buffer, std::endian endian) -> size_t {
                    return codePointSize(encodingNameFor(endian), buffer, codeUnitSize);
                }
            );
        };

        addCodePointRow("hex.builtin.inspector.utf8"_unlocalized,  "UTF-8",    "UTF-8",    sizeof(char8_t),  sizeof(char8_t) * 4);
        addCodePointRow("hex.builtin.inspector.utf16"_unlocalized, "UTF-16LE", "UTF-16BE", sizeof(char16_t), sizeof(char16_t) * 2);
        addCodePointRow("hex.builtin.inspector.utf32"_unlocalized, "UTF-32LE", "UTF-32BE", sizeof(char32_t), sizeof(char32_t));

        // UTF-32 spends 4 bytes per code point, the most of any supported encoding.
        constexpr static auto MaxStringSize = DisplayBudget * 4;

        ContentRegistry::DataInspector::add("hex.builtin.inspector.stringutf8"_unlocalized, 1, MaxStringSize,
            [](auto buffer, auto endian, auto style) {
                std::ignore = endian;
                std::ignore = style;

                auto currSelection = ImHexApi::HexEditor::getSelection();

                std::string value, copyValue;
                bool valid = true;

                if (currSelection.has_value()) {
                    const auto decoded = decodeThroughSelection(buffer, currSelection->size, DisplayBudget,
                        [](std::span<const u8> bytes) { return decodeUtf8Bounded(bytes, 1); });
                    valid = decoded.stopReason != pl::core::DecodeStop::MalformedBytes;

                    copyValue = nulToPicture(decoded.text);
                    value = valid ? formatDecodedString("", decoded, currSelection->size) : "";
                } else {
                    value = "";
                    copyValue = "";
                }

                return [value, copyValue, valid] {
                    if (!valid)
                        ImGuiExt::TextFormattedDisabled("hex.builtin.inspector.invalid"_lang);
                    else
                        ImGuiExt::TextFormatted("{}", value);
                    return copyValue;
                };
            },
            ContentRegistry::DataInspector::EditWidget::TextInput([](const std::string &value, std::endian) -> std::optional<std::vector<u8>> {
                auto bytes = pictureToNul(value);
                if (!isValidUtf8(bytes))
                    return std::nullopt;

                return std::vector<u8>(bytes.begin(), bytes.end());
            }),
            [](const std::vector<u8> &buffer, std::endian) -> size_t {
                auto currSelection = ImHexApi::HexEditor::getSelection();
                const size_t targetSize = currSelection.has_value() ? currSelection->size : 0;

                return extendToWholeCodePoints(buffer, targetSize,
                    [](std::span<const u8> bytes) { return decodeUtf8Bounded(bytes, 1); });
            }
        );

        ContentRegistry::DataInspector::add("hex.builtin.inspector.string16"_unlocalized, sizeof(char16_t), MaxStringSize,
            [](auto buffer, auto endian, auto style) {
                std::ignore = style;

                const auto rowEndian = unicodeEndian(endian);

                auto currSelection = ImHexApi::HexEditor::getSelection();

                std::string value, copyValue;
                bool valid = true;

                if (currSelection.has_value()) {
                    const auto decoded = decodeThroughSelection(buffer, currSelection->size, DisplayBudget,
                        [rowEndian](std::span<const u8> bytes) { return decodeUtf16Bounded(bytes, rowEndian, 1); });
                    valid = decoded.stopReason != pl::core::DecodeStop::MalformedBytes;

                    copyValue = nulToPicture(decoded.text);
                    value = valid ? formatDecodedString("u", decoded, currSelection->size) : "";
                } else {
                    value = "";
                    copyValue = "";
                }

                return [value, copyValue, valid] {
                    if (!valid)
                        ImGuiExt::TextFormattedDisabled("hex.builtin.inspector.invalid"_lang);
                    else
                        ImGuiExt::TextFormatted("{}", value);
                    return copyValue;
                };
            },
            ContentRegistry::DataInspector::EditWidget::TextInput([](const std::string &value, std::endian endian) -> std::optional<std::vector<u8>> {
                auto utf8 = pictureToNul(value);
                if (!isValidUtf8(utf8))
                    return std::nullopt;

                return encodeUtf16(utf8, unicodeEndian(endian));
            }),
            [](const std::vector<u8> &buffer, std::endian endian) -> size_t {
                const auto rowEndian = unicodeEndian(endian);
                auto currSelection = ImHexApi::HexEditor::getSelection();
                const size_t targetSize = currSelection.has_value() ? currSelection->size : 0;

                return extendToWholeCodePoints(buffer, targetSize,
                    [rowEndian](std::span<const u8> bytes) { return decodeUtf16Bounded(bytes, rowEndian, 1); });
            }
        );

        ContentRegistry::DataInspector::add("hex.builtin.inspector.string32"_unlocalized, sizeof(char32_t), MaxStringSize,
            [](auto buffer, auto endian, auto style) {
                std::ignore = style;

                const auto rowEndian = unicodeEndian(endian);

                auto currSelection = ImHexApi::HexEditor::getSelection();

                std::string value, copyValue;
                bool valid = true;

                if (currSelection.has_value()) {
                    const auto decoded = decodeThroughSelection(buffer, currSelection->size, DisplayBudget,
                        [rowEndian](std::span<const u8> bytes) { return decodeUtf32Bounded(bytes, rowEndian, 1); });
                    valid = decoded.stopReason != pl::core::DecodeStop::MalformedBytes;

                    copyValue = nulToPicture(decoded.text);
                    value = valid ? formatDecodedString("U", decoded, currSelection->size) : "";
                } else {
                    value = "";
                    copyValue = "";
                }

                return [value, copyValue, valid] {
                    if (!valid)
                        ImGuiExt::TextFormattedDisabled("hex.builtin.inspector.invalid"_lang);
                    else
                        ImGuiExt::TextFormatted("{}", value);
                    return copyValue;
                };
            },
            ContentRegistry::DataInspector::EditWidget::TextInput([](const std::string &value, std::endian endian) -> std::optional<std::vector<u8>> {
                auto utf8 = pictureToNul(value);
                if (!isValidUtf8(utf8))
                    return std::nullopt;

                return encodeUtf32(utf8, unicodeEndian(endian));
            }),
            [](const std::vector<u8> &buffer, std::endian endian) -> size_t {
                const auto rowEndian = unicodeEndian(endian);
                auto currSelection = ImHexApi::HexEditor::getSelection();
                const size_t targetSize = currSelection.has_value() ? currSelection->size : 0;

                return extendToWholeCodePoints(buffer, targetSize,
                    [rowEndian](std::span<const u8> bytes) { return decodeUtf32Bounded(bytes, rowEndian, 1); });
            }
        );

        constexpr static auto MaxStringLength = 64;

        // Shared with the edit widget below, so it encodes with the same table.
        auto encodingFilePtr = std::make_shared<EncodingFile>();

        ContentRegistry::DataInspector::add("hex.builtin.inspector.custom_encoding"_unlocalized, 1, 512, [encodingFilePtr](const std::vector<u8> &, std::endian, Style) {
            auto &encodingFile = *encodingFilePtr;
            std::string value, copyValue;

            if (encodingFile.valid()) {
                auto currSelection = ImHexApi::HexEditor::getSelection();

                if (currSelection.has_value()) {
                    std::vector<u8> stringBuffer(std::min<size_t>(currSelection->size, 0x1000), 0x00);
                    ImHexApi::Provider::get()->read(currSelection->address, stringBuffer.data(), stringBuffer.size());

                    copyValue = value = encodingFile.decodeAll(stringBuffer);
                    value = hex::limitStringLength(value, MaxStringLength, false);
                } else {
                    value = "";
                    copyValue = "";
                }
            } else {
                value = "Invalid";
            }
            return [encodingFilePtr, value, copyValue]() -> std::string {
                auto &encodingFile = *encodingFilePtr;
                ContentRegistry::DataInspector::drawMenuItems([&] {
                    if (ImGui::MenuItemEx("hex.builtin.inspector.custom_encoding.change"_lang, "あ")) {
                        const auto basePaths = paths::Encodings.read();
                        std::vector<std::fs::path> paths;
                        for (const auto &basePath : basePaths) {
                            for (const auto &entry : std::filesystem::directory_iterator(basePath)) {
                                paths.push_back(entry.path());
                            }
                        }

                        PopupEncodingChooser::open(basePaths, paths, std::vector<fs::ItemFilter>{ {"Thingy Table File", "tbl"} }, false, [encodingFilePtr](const auto &path) {
                            *encodingFilePtr = EncodingFile(EncodingFile::Type::Thingy, path);
                        });
                    }
                });

                if (encodingFile.valid() && !value.empty()) {
                    ImGuiExt::TextFormatted("({})\"{}\"", encodingFile.getName(), value);
                } else {
                    ImGuiExt::TextFormattedDisabled("hex.builtin.inspector.custom_encoding.no_encoding"_lang);
                }

                return copyValue;
            };
        }, ContentRegistry::DataInspector::EditWidget::TextInput([encodingFilePtr](const std::string &value, std::endian) -> std::optional<std::vector<u8>> {
            auto &encodingFile = *encodingFilePtr;
            if (!encodingFile.valid() || !encodingFile.canEncode())
                return {};

            return encodingFile.encodeAll(value).value_or(std::vector<u8>{});
        }));

        ContentRegistry::DataInspector::add("hex.builtin.inspector.time32"_unlocalized, sizeof(u32), [](auto buffer, auto endian, auto style) {
            std::ignore = style;

            time_t endianAdjustedTime = hex::changeEndianness(*reinterpret_cast<u32 *>(buffer.data()), endian);

            std::string value;
            try {
                if (endianAdjustedTime & (1LLU << 31))
                    throw std::runtime_error("MSB is set");

                const auto time = std::gmtime(&endianAdjustedTime);
                if (time == nullptr) {
                    value = "Invalid";
                } else {
                    value = fmt::format("{0:%a, %d.%m.%Y %H:%M:%S}", *time);
                }
            } catch (std::exception &) {
                value = "Invalid";
            }

            return [value] { ImGui::TextUnformatted(value.c_str()); return value; };
        });

    #if defined(TIME_T_SIZE) && TIME_T_SIZE >= 8
        ContentRegistry::DataInspector::add("hex.builtin.inspector.time64"_unlocalized, sizeof(u64), [](auto buffer, auto endian, auto style) {
            std::ignore = style;

            time_t endianAdjustedTime = hex::changeEndianness(*reinterpret_cast<u64 *>(buffer.data()), endian);

            std::string value;
            try {
                if (endianAdjustedTime & (1LLU << 63))
                    throw std::runtime_error("MSB is set");

                const auto time = std::gmtime(&endianAdjustedTime);
                if (time == nullptr) {
                    value = "Invalid";
                } else {
                    value = fmt::format("{0:%a, %d.%m.%Y %H:%M:%S}", *time);
                }
            } catch (std::exception &) {
                value = "Invalid";
            }

            return [value] { ImGui::TextUnformatted(value.c_str()); return value; };
        });
    #endif

        struct DOSDate {
            u16 day   : 5;
            u16 month : 4;
            u16 year  : 7;
        };

        struct DOSTime {
            u16 seconds : 5;
            u16 minutes : 6;
            u16 hours   : 5;
        };

        ContentRegistry::DataInspector::add("hex.builtin.inspector.dos_date"_unlocalized, sizeof(DOSDate), [](auto buffer, auto endian, auto style) {
            std::ignore = style;

            DOSDate date = { };
            std::memcpy(&date, buffer.data(), sizeof(DOSDate));
            date = hex::changeEndianness(date, endian);

            auto value = fmt::format("{}/{}/{}", u8(date.day), u8(date.month), u8(date.year) + 1980);

            return [value] { ImGui::TextUnformatted(value.c_str()); return value; };
        });

        ContentRegistry::DataInspector::add("hex.builtin.inspector.dos_time"_unlocalized, sizeof(DOSTime), [](auto buffer, auto endian, auto style) {
            std::ignore = style;

            DOSTime time = { };
            std::memcpy(&time, buffer.data(), sizeof(DOSTime));
            time = hex::changeEndianness(time, endian);

            auto value = fmt::format("{:02}:{:02}:{:02}", u8(time.hours), u8(time.minutes), u8(time.seconds) * 2);

            return [value] { ImGui::TextUnformatted(value.c_str()); return value; };
        });

        ContentRegistry::DataInspector::add("hex.builtin.inspector.guid"_unlocalized, sizeof(GUID), [](auto buffer, auto endian, auto style) {
            std::ignore = style;

            GUID guid = { };
            std::memcpy(&guid, buffer.data(), sizeof(GUID));
            auto value = fmt::format("{}{{{:08X}-{:04X}-{:04X}-{:02X}{:02X}-{:02X}{:02X}{:02X}{:02X}{:02X}{:02X}}}",
                (hex::changeEndianness(guid.data3, endian) >> 12) <= 5 && ((guid.data4[0] >> 4) >= 8 || (guid.data4[0] >> 4) == 0) ? "" : "Invalid ",
                hex::changeEndianness(guid.data1, endian),
                hex::changeEndianness(guid.data2, endian),
                hex::changeEndianness(guid.data3, endian),
                guid.data4[0],
                guid.data4[1],
                guid.data4[2],
                guid.data4[3],
                guid.data4[4],
                guid.data4[5],
                guid.data4[6],
                guid.data4[7]);

            return [value] { ImGui::TextUnformatted(value.c_str()); return value; };
        });

        ContentRegistry::DataInspector::add("hex.builtin.inspector.rgba8"_unlocalized, sizeof(u32), [](auto buffer, auto endian, auto style) {
            std::ignore = style;

            ImColor value(hex::changeEndianness(*reinterpret_cast<u32 *>(buffer.data()), endian));

            auto copyValue = fmt::format("#{:02X}{:02X}{:02X}{:02X}", u8(0xFF * (value.Value.x)), u8(0xFF * (value.Value.y)), u8(0xFF * (value.Value.z)), u8(0xFF * (value.Value.w)));

            return [value, copyValue] {
                ImGui::ColorButton("##inspectorColor", value, ImGuiColorEditFlags_None, ImVec2(ImGui::GetColumnWidth(), ImGui::GetTextLineHeight()));
                return copyValue;
            };
        });

        ContentRegistry::DataInspector::add("hex.builtin.inspector.rgb565"_unlocalized, sizeof(u16), [](auto buffer, auto endian, auto style) {
            std::ignore = style;

            auto value = hex::changeEndianness(*reinterpret_cast<u16 *>(buffer.data()), endian);
            ImColor color((value & 0x1F) << 3, ((value >> 5) & 0x3F) << 2, ((value >> 11) & 0x1F) << 3, 0xFF);

            auto copyValue = fmt::format("#{:02X}{:02X}{:02X}", u8(0xFF * (color.Value.x)), u8(0xFF * (color.Value.y)), u8(0xFF * (color.Value.z)), 0xFF);

            return [color, copyValue] {
                ImGui::ColorButton("##inspectorColor", color, ImGuiColorEditFlags_AlphaOpaque, ImVec2(ImGui::GetColumnWidth(), ImGui::GetTextLineHeight()));
                return copyValue;
            };
        });
    }
    // clang-format on

}

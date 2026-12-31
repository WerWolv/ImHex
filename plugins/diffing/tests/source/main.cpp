#include <hex/test/tests.hpp>
#include <hex/api/content_registry/diffing.hpp>
#include <hex/api/task_manager.hpp>
#include <hex/providers/memory_provider.hpp>

#include <fmt/format.h>

#include <string>
#include <vector>

using namespace hex;

namespace {

    using ContentRegistry::Diffing::DifferenceType;
    using ContentRegistry::Diffing::DiffTree;

    std::string toString(const DiffTree &tree) {
        std::string result;
        for (const auto &[interval, type] : tree) {
            const char *name = "Match";
            switch (type) {
                case DifferenceType::Match:     break;
                case DifferenceType::Insertion: name = "Insertion"; break;
                case DifferenceType::Deletion:  name = "Deletion";  break;
                case DifferenceType::Mismatch:  name = "Mismatch";  break;
            }

            result += fmt::format("{} [0x{:X}, 0x{:X}] ", name, interval.start, interval.end);
        }

        return result;
    }

    /**
     * @brief Runs the byte-by-byte algorithm the way the diffing view does
     * @return The differences to show in provider A and in provider B. The ends of the ranges are inclusive
     */
    std::vector<std::string> compare(prv::Provider &providerA, prv::Provider &providerB) {
        std::vector<std::string> result;

        for (const auto &algorithm : ContentRegistry::Diffing::impl::getAlgorithms()) {
            if (algorithm->getUnlocalizedName() != "hex.diffing.algorithm.simple.name"_unlocalized)
                continue;

            // The algorithm reports its progress to the task it runs in
            TaskManager::createBackgroundTask("Diffing", [&](Task &) {
                for (const auto &differences : algorithm->analyze(&providerA, &providerB))
                    result.push_back(toString(differences));
            }).wait();
        }

        return result;
    }

}

TEST_SEQUENCE("ByteByByte/ModifiedBytes") {
    INIT_PLUGIN("Diffing");

    prv::MemoryProvider providerA({ 0x11, 0x22, 0x33, 0x44 }), providerB({ 0x11, 0xAA, 0xBB, 0x44 });

    const auto differences = compare(providerA, providerB);
    TEST_ASSERT(differences.size() == 2);
    TEST_ASSERT(differences[0] == "Mismatch [0x1, 0x2] ", "A: {}", differences[0]);
    TEST_ASSERT(differences[1] == "Mismatch [0x1, 0x2] ", "B: {}", differences[1]);

    TEST_SUCCESS();
};

TEST_SEQUENCE("ByteByByte/AddedBytesAtTheEnd") {
    INIT_PLUGIN("Diffing");

    prv::MemoryProvider providerA({ 0x11, 0x22, 0x33, 0x44, 0x55, 0x66 }), providerB({ 0x11, 0x22, 0x33 });

    const auto differences = compare(providerA, providerB);
    TEST_ASSERT(differences.size() == 2);
    TEST_ASSERT(differences[0] == "Insertion [0x3, 0x5] ", "A: {}", differences[0]);
    TEST_ASSERT(differences[1] == "Insertion [0x3, 0x5] ", "B: {}", differences[1]);

    TEST_SUCCESS();
};

TEST_SEQUENCE("ByteByByte/RemovedBytesAtTheEnd") {
    INIT_PLUGIN("Diffing");

    prv::MemoryProvider providerA({ 0x11, 0x22, 0x33 }), providerB({ 0x11, 0x22, 0x33, 0x44, 0x55, 0x66 });

    const auto differences = compare(providerA, providerB);
    TEST_ASSERT(differences.size() == 2);
    TEST_ASSERT(differences[0] == "Deletion [0x3, 0x5] ", "A: {}", differences[0]);
    TEST_ASSERT(differences[1] == "Deletion [0x3, 0x5] ", "B: {}", differences[1]);

    TEST_SUCCESS();
};

TEST_SEQUENCE("ByteByByte/BaseAddress") {
    INIT_PLUGIN("Diffing");

    prv::MemoryProvider providerA({ 0x11, 0x22, 0x33, 0x44 }), providerB({ 0x11, 0xAA, 0x33 });
    providerA.setBaseAddress(0x1000);
    providerB.setBaseAddress(0x2000);

    // Every provider needs the differences at its own addresses
    const auto differences = compare(providerA, providerB);
    TEST_ASSERT(differences.size() == 2);
    TEST_ASSERT(differences[0] == "Mismatch [0x1001, 0x1001] Insertion [0x1003, 0x1003] ", "A: {}", differences[0]);
    TEST_ASSERT(differences[1] == "Mismatch [0x2001, 0x2001] Insertion [0x2003, 0x2003] ", "B: {}", differences[1]);

    TEST_SUCCESS();
};

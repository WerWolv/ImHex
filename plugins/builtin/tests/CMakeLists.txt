project(${IMHEX_PLUGIN_NAME}_tests)

# Add new tests here #
set(AVAILABLE_TESTS
    Providers/ReadWrite
    Providers/InvalidResize
    Providers/UndoRedoInsertBaseAddress
    Project/ParseLegacy
    Project/ImportLegacy
    Project/MigrateLegacy
    Project/CommandLineOpen
    Project/CommandLineOpenFile
    Project/ProviderOpenState
    Project/FolderSemantics
    Project/FileOperations
    Project/PortableExport
    Project/CreatePreservesExistingProject
    Project/InvalidLoadPreservesSession
    Project/MembershipPreservesAnalysis
    Project/ReopenPreservesOtherPendingAnalysis
    Project/DetachMaterializesOnEdit
    Project/MoveGuardsPreserveFiles
    Project/TrashRestoreConflictsAndOrder
    Project/TrashRestoresAssociationsAfterReload
    Project/ExportFailureDoesNotModifySources
    Project/ExportCollisionsClosedAndSharedSources
    Project/AutosaveWritesOnlyDirtyMetadata
    Project/AutosaveRetriesAndExplicitSaveWins
    Project/RecentIdentityUsesFullPath
    Encoding/ChooserLabels
    PatternLanguage/ReadStringDecodesPragmaEncoding
)
if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
    list(APPEND AVAILABLE_TESTS Project/TemporaryPromotion Project/RecoverMissingSource Project/QuarantineCorruptScratch)
endif()

add_library(${PROJECT_NAME} OBJECT
    source/main.cpp
    source/project_regressions.cpp
)

target_include_directories(${PROJECT_NAME} PUBLIC ${CMAKE_SOURCE_DIR}/plugins/builtin/include)

target_link_libraries(${PROJECT_NAME} PRIVATE libimhex)

foreach (test IN LISTS AVAILABLE_TESTS)
    add_test(NAME "Plugin_${IMHEX_PLUGIN_NAME}/${test}" COMMAND $<TARGET_FILE:plugins_test> "${test}" WORKING_DIRECTORY ${CMAKE_BINARY_DIR})
    set_tests_properties("Plugin_${IMHEX_PLUGIN_NAME}/${test}" PROPERTIES
        ENVIRONMENT "IMHEX_TEST_PLUGIN_PATH=$<TARGET_FILE_DIR:${IMHEX_PLUGIN_NAME}>"
    )
    if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
        # Project tests must never modify the user's scratch session or recents.
        set(test_home "${CMAKE_BINARY_DIR}/test-config/${test}")
        file(MAKE_DIRECTORY "${test_home}/config/imhex/config" "${test_home}/config/imhex/recent" "${test_home}/data/imhex/magic")
        set_property(TEST "Plugin_${IMHEX_PLUGIN_NAME}/${test}" APPEND PROPERTY ENVIRONMENT
            "XDG_CONFIG_HOME=${test_home}/config" "XDG_DATA_HOME=${test_home}/data" "XDG_DATA_DIRS=${test_home}/data")
    endif()
endforeach ()

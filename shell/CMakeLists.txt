cmake_minimum_required(VERSION 3.16)
project(pst_shell CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTOMOC ON)  # Q_OBJECT classes need moc-generated vtables

find_package(Qt6 REQUIRED COMPONENTS Widgets Test)
enable_testing()  # without this, ctest sees no test registrations at all

# The Rust core is compiled by cargo into a staticlib; cmake only links it.
set(CARGO_BIN "$ENV{CARGO_BIN}")
if(NOT CARGO_BIN)
    find_program(CARGO_BIN cargo)
endif()
if(NOT CARGO_BIN)
    set(CARGO_BIN "$ENV{HOME}/.cargo/bin/cargo")
endif()

set(REPO_ROOT "${CMAKE_SOURCE_DIR}/..")
set(PSTCORE_STATIC "${REPO_ROOT}/target/release/libpstcore.a")

add_custom_target(pstcore_static
    COMMAND ${CARGO_BIN} rustc --release --lib --crate-type staticlib
    WORKING_DIRECTORY "${REPO_ROOT}"
)

add_executable(pstshell
    src/main.cpp
    src/open_controller.cpp
    src/folder_tree_model.cpp
    src/shell_window.cpp
    src/theme.cpp
    src/folder_tree_delegate.cpp
)
target_include_directories(pstshell PRIVATE "${REPO_ROOT}/binding/include")
target_compile_definitions(pstshell PRIVATE
    TOKENS_PATH="${REPO_ROOT}/docs/tokens.json")
target_link_libraries(pstshell PRIVATE Qt6::Widgets "${PSTCORE_STATIC}" pthread)

add_executable(test_open_controller
    tests/test_open_controller.cpp
    src/open_controller.cpp
    src/folder_tree_model.cpp
    src/shell_window.cpp
    src/theme.cpp
    src/folder_tree_delegate.cpp
)
target_include_directories(test_open_controller PRIVATE "${REPO_ROOT}/binding/include")
target_compile_definitions(test_open_controller PRIVATE
    FIXTURES_DIR="${REPO_ROOT}/tests/fixtures"
    TOKENS_PATH="${REPO_ROOT}/docs/tokens.json")
target_link_libraries(test_open_controller PRIVATE
    Qt6::Test Qt6::Widgets "${PSTCORE_STATIC}" pthread)

add_test(NAME open_controller COMMAND test_open_controller)

# T7: the render check proves the shell paints the token values, not a
# hand-written style copy (QT_QPA_PLATFORM=offscreen for headless grabs).
add_executable(test_token_rendering
    tests/test_token_rendering.cpp
    src/open_controller.cpp
    src/folder_tree_model.cpp
    src/shell_window.cpp
    src/theme.cpp
    src/folder_tree_delegate.cpp
)
target_include_directories(test_token_rendering PRIVATE "${REPO_ROOT}/binding/include")
target_compile_definitions(test_token_rendering PRIVATE
    FIXTURES_DIR="${REPO_ROOT}/tests/fixtures"
    TOKENS_PATH="${REPO_ROOT}/docs/tokens.json")
target_link_libraries(test_token_rendering PRIVATE
    Qt6::Test Qt6::Widgets "${PSTCORE_STATIC}" pthread)

add_test(NAME token_rendering COMMAND test_token_rendering)

# T8: the thin E2E journey launches the *built* pstshell binary through the
# §8-escalation-3 automation seam and asserts painted pixels + the log record.
# It never links the core itself — it tests the shipped artifact.
add_executable(e2e_journey
    tests/e2e_journey.cpp
    src/theme.cpp
)
target_compile_definitions(e2e_journey PRIVATE
    PSTSHELL_BIN="${CMAKE_BINARY_DIR}/pstshell"
    FIXTURES_DIR="${REPO_ROOT}/tests/fixtures"
    TOKENS_PATH="${REPO_ROOT}/docs/tokens.json")
target_link_libraries(e2e_journey PRIVATE Qt6::Test Qt6::Widgets)

add_test(NAME e2e_journey COMMAND e2e_journey)
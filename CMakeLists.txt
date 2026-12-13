cmake_minimum_required(VERSION 3.21)
project(PasswordPolicyChecker VERSION 1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTORCC ON)

find_package(Qt6 6.2 REQUIRED COMPONENTS Widgets)
find_package(OpenSSL REQUIRED)

qt_add_executable(password_policy_checker
    src/main.cpp
    src/model.h
    src/evaluator.h
    src/evaluator.cpp
    src/auth.h
    src/auth.cpp
    src/storage.h
    src/storage.cpp
    src/policymanager.h
    src/policymanager.cpp
    src/exporter.h
    src/exporter.cpp
    src/formatters.h
    src/formatters.cpp
    src/appinfo.h
    src/appinfo.cpp
    src/mainwindow.h
    src/mainwindow.cpp
    resources/resources.qrc
)

target_link_libraries(password_policy_checker
    PRIVATE
        Qt6::Widgets
        OpenSSL::Crypto
)

file(COPY config DESTINATION ${CMAKE_BINARY_DIR})

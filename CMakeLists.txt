cmake_minimum_required(VERSION 3.21)
project(PasswordPolicyChecker VERSION 1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_AUTORCC ON)

include(GNUInstallDirs)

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

# Для запуска из каталога сборки:
# MainWindow ищет config/policies.json рядом с исполняемым файлом.
file(COPY "${CMAKE_CURRENT_SOURCE_DIR}/config"
     DESTINATION "${CMAKE_CURRENT_BINARY_DIR}")

# Устанавливаем программу в bin.
install(TARGETS password_policy_checker
    RUNTIME DESTINATION "${CMAKE_INSTALL_BINDIR}"
)

# Сохраняем ожидаемую приложением структуру:
# <каталог программы>/config/policies.json
install(DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}/config/"
    DESTINATION "${CMAKE_INSTALL_BINDIR}/config"
)

# Иконка для меню приложений Linux.
install(FILES "${CMAKE_CURRENT_SOURCE_DIR}/resources/app-icon.png"
    DESTINATION "${CMAKE_INSTALL_DATAROOTDIR}/icons/hicolor/512x512/apps"
    RENAME password-policy-checker.png
)

# Создаём .desktop-файл с абсолютным путём к установленной программе.
configure_file(
    "${CMAKE_CURRENT_SOURCE_DIR}/packaging/password-policy-checker.desktop.in"
    "${CMAKE_CURRENT_BINARY_DIR}/password-policy-checker.desktop"
    @ONLY
)

install(FILES "${CMAKE_CURRENT_BINARY_DIR}/password-policy-checker.desktop"
    DESTINATION "${CMAKE_INSTALL_DATAROOTDIR}/applications"
)

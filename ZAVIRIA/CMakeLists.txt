cmake_minimum_required(VERSION 3.24)
if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "" FORCE)
endif()
project(ZAVIRIA LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(MSVC)
    set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreadedDLL")
endif()

# ---------------------------------------------------------------- ядро (без интерфейса)
set(CORE_APP
    Brain Ears SpeechHealth Chatter Input Skills AudioOut NeuralVoice Log Messenger Fuzzy ScreenLinks
    SystemMonitor MediaNow Telegram TelegramLogin RemoteDesktop Pult Rates Notch Downloads FileGuard
    Notifications Fps AudioBands AudioDevices Lyrics PieMenu ScreenTranslate ScreenSearch ModelStore FileSearch
    PowerMode Screen DiscordRpc Autostart Scenarios Uninstall ScenarioMaker Wallpaper LookFile EcoMode
    ProcessMonitor ProcessGovernor Weather Browser Pc BodySounds Sidecar Knowledge SileroVoice
    EspeechVoice ChatterboxVoice TrackWave OfflineSkills OfflineTranslate Json Launcher LocalAi Security
    Spake2 ExtraSkills ChatHistory Glyphs Lang QrCode Settings Updater State TextUtils ThemeCore Voice Overlay)
# уже переносимые модули: собираются и в Linux (остальные переносим по одному — см. docs/linux-port.md)
set(CORE_PORTABLE AudioOut Chatter ChatHistory Fuzzy Glyphs Json Lang Log QrCode Rates Settings SpeechHealth State TextUtils TrackWave)

if(WIN32)
    set(CORE_SOURCES whisper.cpp aneforge/whisper-aneforge.cpp third_party/supertonic/helper.cpp
        platform/win/Os.cpp platform/win/Http.cpp platform/win/Layout.cpp)
    foreach(name IN LISTS CORE_APP)
        list(APPEND CORE_SOURCES app/${name}.cpp)
    endforeach()
else()
    set(CORE_SOURCES platform/linux/Os.cpp platform/linux/Http.cpp platform/linux/Layout.cpp)
    foreach(name IN LISTS CORE_PORTABLE)
        list(APPEND CORE_SOURCES app/${name}.cpp)
    endforeach()
endif()

add_library(zaviria_core STATIC ${CORE_SOURCES})
target_include_directories(zaviria_core PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR} ${CMAKE_CURRENT_SOURCE_DIR}/app ${CMAKE_CURRENT_SOURCE_DIR}/third_party/onnxruntime/include)
if(WIN32)
    target_compile_definitions(zaviria_core PUBLIC
        NDEBUG _WINDOWS UNICODE _UNICODE _CRT_SECURE_NO_WARNINGS _SILENCE_CXX20_U8PATH_DEPRECATION_WARNING
        GGML_CPU_GENERIC GGML_USE_CPU)
    target_compile_options(zaviria_core PUBLIC /utf-8 /MP /W3 /wd4996 /permissive- /Zc:__cplusplus /arch:AVX2 /fp:fast /Oi /Gy)
    set_source_files_properties(third_party/supertonic/helper.cpp PROPERTIES COMPILE_OPTIONS "/std:c++17;/w")
    target_link_directories(zaviria_core PUBLIC
        ${CMAKE_CURRENT_SOURCE_DIR}/third_party/onnxruntime/lib ${CMAKE_CURRENT_SOURCE_DIR}/third_party/ggml-vk/lib)
    target_link_libraries(zaviria_core PUBLIC
        onnxruntime ggml ggml-cpu ggml-vulkan ggml-base vulkan-1
        windowsapp dwmapi wtsapi32 winhttp ws2_32 bcrypt crypt32 ncrypt shlwapi comctl32 uxtheme winmm
        gdiplus ole32 oleaut32 uuid shell32 user32 gdi32 advapi32 psapi pdh iphlpapi powrprof dxgi d3d11 d3dcompiler
        mfplat mfuuid mf mfreadwrite propsys setupapi version wininet secur32 ntdll dbghelp)
else()
    find_package(CURL REQUIRED)
    find_package(Threads REQUIRED)
    target_compile_definitions(zaviria_core PUBLIC NDEBUG)
    target_compile_options(zaviria_core PRIVATE -Wall -Wextra -Wno-unused-parameter -Wno-sign-compare -O2)
    target_link_libraries(zaviria_core PUBLIC CURL::libcurl Threads::Threads)
endif()

# ---------------------------------------------------------------- интерфейс на Qt Quick
option(ZAVIRIA_CORE_ONLY "собрать только ядро" OFF)
if(ZAVIRIA_CORE_ONLY OR NOT WIN32) # в Linux пока только ядро: интерфейс подключим, когда перенесём мосты qt/
    return()
endif()
find_package(Qt6 6.12 REQUIRED COMPONENTS Core Gui Qml Quick QuickControls2 Svg ShaderTools)
qt_standard_project_setup(REQUIRES 6.12)

qt_add_executable(ZAVIRIA WIN32
    qt/main.cpp qt/AppBridge.cpp qt/AppBridge.h qt/ChatModel.cpp qt/ChatModel.h
    qt/WindowFrame.cpp qt/WindowFrame.h qt/CoverProvider.cpp qt/CoverProvider.h qt/LegacyHooks.cpp qt/Prefs.cpp qt/Prefs.h qt/Procs.cpp qt/Procs.h qt/Scen.cpp qt/Scen.h qt/PieEd.cpp qt/PieEd.h
    qt/Wallpapers.cpp qt/Wallpapers.h qt/WallVideo.cpp qt/WallVideo.h
    ZAVIRIA.rc qt/zaviria.manifest)

set_source_files_properties(qml/Theme.qml qml/SettingsData.qml PROPERTIES QT_QML_SINGLETON_TYPE TRUE)
qt_add_qml_module(ZAVIRIA
    URI Zaviria
    VERSION 1.0
    RESOURCE_PREFIX /qt/qml
    NO_RESOURCE_TARGET_PATH
    QML_FILES
        qml/Main.qml qml/Theme.qml qml/TitleBar.qml qml/TabCapsule.qml qml/Splash.qml
        qml/HomePage.qml qml/Capsule.qml qml/WeatherLine.qml qml/ChatView.qml qml/PlusMenu.qml
        qml/Backdrop.qml qml/GlassPanel.qml qml/IconButton.qml qml/Icon.qml
        qml/PopupBg.qml qml/FocusRing.qml qml/Toggle.qml qml/Segmented.qml qml/SmoothWheel.qml qml/Dropdown.qml qml/ZSlider.qml qml/ZField.qml qml/ZButton.qml
        qml/SettingRow.qml qml/SettingControl.qml qml/SettingLine.qml qml/SettingsGroup.qml qml/ModelStoreList.qml qml/AccountCard.qml
        qml/SettingsData.qml qml/SettingsPage.qml qml/ProcessesPage.qml qml/ProcRow.qml qml/Spark.qml qml/ScenariosPage.qml qml/ScenCard.qml qml/ScenPanel.qml qml/PieEditor.qml qml/ResBlocks.qml
        qml/SetupWizard.qml qml/Tour.qml qml/Toast.qml qml/NotifyButton.qml
)
# библиотеки и модули Qt — в папке runtime
qt_add_resources(ZAVIRIA "zaviria_qtconf" PREFIX "/qt/etc" BASE qt FILES qt/qt.conf)
qt_add_resources(ZAVIRIA "zaviria_images" PREFIX "/img" BASE ../assets FILES ../assets/logo.png)

qt_add_shaders(ZAVIRIA "zaviria_shaders"
    PREFIX "/"
    BASE qml
    FILES qml/shaders/graphite.frag)

target_compile_options(ZAVIRIA PRIVATE /utf-8 /permissive- /Zc:__cplusplus)
target_compile_definitions(ZAVIRIA PRIVATE NOMINMAX)
target_include_directories(ZAVIRIA PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/qt)
target_link_options(ZAVIRIA PRIVATE /DEPENDENTLOADFLAG:0xA00 /MANIFEST:EMBED)
target_link_libraries(ZAVIRIA PRIVATE zaviria_core Qt6::Core Qt6::Gui Qt6::Qml Qt6::Quick Qt6::QuickControls2 Qt6::Svg comdlg32)
set_target_properties(ZAVIRIA PROPERTIES RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)

# переводы: qsTr() → английский
find_package(Qt6 REQUIRED COMPONENTS LinguistTools)
qt_add_translations(ZAVIRIA TS_FILES i18n/zaviria_en.ts SOURCE_TARGETS ZAVIRIA RESOURCE_PREFIX /i18n LUPDATE_OPTIONS -no-obsolete)

# движок нейросети и шрифты — в runtime рядом с exe (библиотеки Qt раскладывает tools/dev/layout.ps1)
add_custom_command(TARGET ZAVIRIA POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_directory ${CMAKE_CURRENT_SOURCE_DIR}/fonts $<TARGET_FILE_DIR:ZAVIRIA>/runtime/fonts
    COMMAND ${CMAKE_COMMAND} -E copy_directory ${CMAKE_CURRENT_SOURCE_DIR}/third_party/llama.cpp $<TARGET_FILE_DIR:ZAVIRIA>/runtime/llama.cpp
    VERBATIM)

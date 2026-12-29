# SynthPatch app: Qt 6 Quick + Qt Bluetooth + Qt Network + Qt SQL + Qt Multimedia.
#
# Open this file in Qt Creator and pick a kit:
#   * "Android Qt 6.x arm64"  builds an .apk and installs it on the phone over USB
#   * "Desktop Qt 6.x"        runs on the PC. Start it with --demo to try the pages without the module
# Android needs Qt 6.5 or newer (for the Bluetooth permission).
cmake_minimum_required(VERSION 3.16)
project(SynthPatchApp VERSION 2.8.1 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

find_package(Qt6 6.4 REQUIRED COMPONENTS Quick QuickControls2 QuickDialogs2 Bluetooth Network Sql Multimedia)
qt_standard_project_setup()
# Qt >= 6.5: use the new places for QML files (Android needs this)
if(QT_KNOWN_POLICY_QTP0001)
    qt_policy(SET QTP0001 NEW)
endif()
if(QT_KNOWN_POLICY_QTP0004)
    qt_policy(SET QTP0004 NEW)
endif()

qt_add_executable(SynthPatchApp
    src/main.cpp src/Phone.h
    src/Link.h
    src/BleLink.h src/BleLink.cpp
    src/WifiLink.h src/WifiLink.cpp src/mdns.h
    src/Connection.h src/Connection.cpp
    src/DemoLink.h src/DemoLink.cpp
    src/Module.h src/Module.cpp
    src/answers.h
    src/History.h src/History.cpp
    src/sound.h src/decode.h src/decode.cpp src/upload.h src/upload.cpp
    src/rig.h src/rig.cpp src/rig_id.h src/rig_seq.cpp src/rig_board.cpp src/rig_ports.cpp src/rig_curve.cpp
)

qt_add_qml_module(SynthPatchApp
    URI SynthPatch
    VERSION 1.0
    QML_FILES
        qml/Main.qml
        qml/Btn.qml
        qml/Txt.qml
        qml/Card.qml
        qml/ConnectPage.qml
        qml/NetworkPage.qml
        qml/Drawing.qml
        qml/Field.qml
        qml/BuildPage.qml
        qml/Board.qml
        qml/Sheet.qml
        qml/Fader.qml
        qml/Editor.qml
        qml/Tiles.qml
        qml/BayPage.qml
        qml/SequencerPage.qml
        qml/StepEditor.qml
        qml/PianoRoll.qml
        qml/Graph.qml
        qml/ToolView.qml
        qml/TunePage.qml
        qml/HistoryPage.qml
        qml/Chart.qml
        qml/PatchPage.qml
)

# The pretend module (--demo) uses the same bleproto.h as the real one
target_include_directories(SynthPatchApp PRIVATE src ../firmware/driftlog/include ../firmware/synthpatch/lib/engine)
target_link_libraries(SynthPatchApp PRIVATE Qt6::Quick Qt6::QuickControls2 Qt6::QuickDialogs2 Qt6::Bluetooth Qt6::Network Qt6::Sql Qt6::Multimedia)

set_target_properties(SynthPatchApp PROPERTIES
    QT_ANDROID_PACKAGE_NAME be.jokke.synthpatch
    QT_ANDROID_TARGET_SDK_VERSION 34
    QT_ANDROID_VERSION_NAME 2.8.1
    QT_ANDROID_VERSION_CODE 11
    WIN32_EXECUTABLE TRUE
    MACOSX_BUNDLE TRUE
)

# The name under the icon on the phone. Qt writes the Android manifest itself and calls the app after its
# target; so take Qt's own manifest and only fill in our name (from brand.h) and our icon.
if(ANDROID)
    file(STRINGS ../firmware/driftlog/include/brand.h brand REGEX "define BRAND_REST ")
    string(REGEX REPLACE ".*\"(.*)\".*" "\\1" brand "${brand}")
    file(READ "${Qt6_DIR}/../../../src/android/templates/AndroidManifest.xml" manifest)
    string(REPLACE "android:label=\"-- %%INSERT_APP_NAME%% --\"" "android:label=\"${brand}\"" manifest "${manifest}")
    string(REPLACE "<application" "<application android:icon=\"@drawable/icon\"" manifest "${manifest}")
    # Our own activity, that also comes back when Android threw the screen away (ShackActivity.java)
    string(REPLACE "org.qtproject.qt.android.bindings.QtActivity" "be.jokke.synthpatch.ShackActivity" manifest "${manifest}")
    string(REPLACE "</application>" "<activity android:name=\"be.jokke.synthpatch.RestartActivity\" android:process=\":restart\" android:exported=\"false\" android:excludeFromRecents=\"true\" android:theme=\"@android:style/Theme.Translucent.NoTitleBar\"/>\n    </application>" manifest "${manifest}")
    file(COPY android/res android/src DESTINATION "${CMAKE_BINARY_DIR}/android-files")
    file(WRITE "${CMAKE_BINARY_DIR}/android-files/AndroidManifest.xml" "${manifest}")
    set_target_properties(SynthPatchApp PROPERTIES QT_ANDROID_PACKAGE_SOURCE_DIR "${CMAKE_BINARY_DIR}/android-files")
endif()

# The tests run on the PC, so a phone build leaves them out
if(NOT ANDROID)
# ctest --test-dir build. This one needs no Qt
enable_testing()
add_executable(test_answers tests/test_answers.cpp)
target_include_directories(test_answers PRIVATE src ../firmware/driftlog/include ../firmware/synthpatch/lib/engine)
add_test(NAME answers COMMAND test_answers)

# The whole way: button -> Module -> pretend module and back
add_executable(test_module tests/test_module.cpp src/History.h src/History.cpp src/Link.h src/DemoLink.h src/DemoLink.cpp src/Module.h src/Module.cpp
    src/rig.h src/rig.cpp src/rig_id.h src/rig_seq.cpp src/rig_board.cpp src/rig_ports.cpp src/rig_curve.cpp)
target_include_directories(test_module PRIVATE src ../firmware/driftlog/include ../firmware/synthpatch/lib/engine)
target_link_libraries(test_module PRIVATE Qt6::Core Qt6::Sql)
add_test(NAME module COMMAND test_module)

# Over WiFi: finding the module and asking it things, with a small web server that plays the module
add_executable(test_wifi tests/test_wifi.cpp src/Link.h src/WifiLink.h src/WifiLink.cpp src/mdns.h src/upload.h src/upload.cpp src/Connection.h src/Connection.cpp
    src/DemoLink.h src/DemoLink.cpp src/Module.h src/Module.cpp
    src/rig.h src/rig.cpp src/rig_id.h src/rig_seq.cpp src/rig_board.cpp src/rig_ports.cpp src/rig_curve.cpp)
target_include_directories(test_wifi PRIVATE src ../firmware/driftlog/include ../firmware/synthpatch/lib/engine)
target_link_libraries(test_wifi PRIVATE Qt6::Core Qt6::Network)
add_test(NAME wifi COMMAND test_wifi)

# Building patches by tapping. No Qt either
add_executable(test_rig tests/test_rig.cpp src/rig.h src/rig.cpp src/rig_id.h src/rig_seq.cpp src/rig_board.cpp src/rig_ports.cpp src/rig_curve.cpp)
target_include_directories(test_rig PRIVATE src ../firmware/driftlog/include ../firmware/synthpatch/lib/engine)
add_test(NAME rig COMMAND test_rig)
endif()

# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright © 2019 by The qTox Project Contributors
# Copyright © 2024-2025 The TokTok team.

################################################################################
#
# :: Testing
#
################################################################################

enable_testing()

function(auto_test subsystem module extra_res extra_libs)
  # 通用测试入口支持原生平台与隔离运行器，焦点行为不能用 offscreen 冒充桌面。
  cmake_parse_arguments(TEST_CONFIG "" "PLATFORM" "RUNNER" ${ARGN})
  if(NOT TEST_CONFIG_PLATFORM)
    set(TEST_CONFIG_PLATFORM offscreen)
  endif()
  # 使用核心模拟对象的测试需要其初始化的公共资源，统一在入口补齐。
  if("mock_library" IN_LIST extra_libs)
    list(APPEND extra_res ${${BINARY_NAME}_RESOURCES})
    list(REMOVE_DUPLICATES extra_res)
  endif()
  add_executable(test_${module}
    test/${subsystem}/${module}_test.cpp ${extra_res})
  target_link_libraries(test_${module}
    ${BINARY_NAME}_static
    ${CHECK_LIBRARIES}
    Qt6::Test
    ${extra_libs})
  if(QT_FEATURE_static)
    target_link_libraries(test_${module}
      Qt6::QOffscreenIntegrationPlugin)
  endif()
  add_test(
    NAME test_${module}
    COMMAND ${TEST_CONFIG_RUNNER} ${TEST_CROSSCOMPILING_EMULATOR} $<TARGET_FILE:test_${module}>)
  # don't require a display server for GUI tests
  set_tests_properties(test_${module} PROPERTIES
    ENVIRONMENT "QT_QPA_PLATFORM=${TEST_CONFIG_PLATFORM}")
endfunction()

add_subdirectory(test/mock)
add_subdirectory(test/dbutility)

set(TEST_RESOURCES test/resources/test_data.qrc ${${BINARY_NAME}_RESOURCES})

# keep-sorted start
auto_test(chatlog chatlinecontentproxy "" "")
auto_test(chatlog chatlinestorage "" "")
auto_test(chatlog chatwidget "" "mock_library")
auto_test(chatlog imagefiletype "" "")
auto_test(chatlog text "" "")
auto_test(chatlog textformatter "" "")
auto_test(platform crashdiagnostics "" "")
auto_test(core chatid "" "")
auto_test(core conferencefilekey "" "")
auto_test(core core "${${BINARY_NAME}_RESOURCES}" "mock_library")
auto_test(core corefile "${${BINARY_NAME}_RESOURCES}" "mock_library")
auto_test(core fileprogress "" "")
auto_test(core groupmemberprofile "" "")
auto_test(core grouptyping "" "")
auto_test(core recoveryvault "" "")
auto_test(core toxfile "" "")
auto_test(core toxid "" "")
auto_test(core toxstring "" "")
auto_test(model chathistory "" "")
auto_test(model conferencemessagedispatcher "" "mock_library")
auto_test(model conference "" "mock_library")
auto_test(model exiftransform "" "")
auto_test(model friend "" "")
auto_test(model friendlistmanager "" "")
auto_test(model friendmessagedispatcher "" "")
auto_test(model messageprocessor "" "")
auto_test(model notificationgenerator "" "mock_library")
auto_test(model sessionchatlog "" "")
auto_test(net bsu "${${BINARY_NAME}_RESOURCES}" "") # needs nodes list
auto_test(net updatecache "" "")
auto_test(net updatecheck "${${BINARY_NAME}_RESOURCES}" "")
auto_test(net betachannel "${${BINARY_NAME}_RESOURCES}" "")
auto_test(net friendcontrolprotocol "" "")
auto_test(net remotecontrol "" "")
auto_test(net sharedfile "" "")
auto_test(net updateversion "" "")
auto_test(persistence diagnosticexport "" "")
auto_test(persistence historydiagnostics "" "")
auto_test(persistence dbschema "" "dbutility_library")
auto_test(persistence database_rekey "" "")
auto_test(persistence/dbupgrade dbTo11 "" "dbutility_library")
auto_test(persistence offlinemsgengine "" "")
auto_test(persistence paths "" "")
auto_test(persistence messageattachmentcleanup "" "")
auto_test(persistence settings "" "")
if("EmojiOne" IN_LIST SMILEY_PACKS)
  auto_test(persistence smileypack "${SMILEY_RESOURCES}" "") # needs emojione
endif()
auto_test(video videomode "" "")
auto_test(video videoframe "" "${LIBAVUTIL_LIBRARIES}")
auto_test(widget chatbackgroundlayer "" "")
auto_test(widget combopopupfilter "" "")
auto_test(widget filesform "" "")
auto_test(widget filetransferwidget "${${BINARY_NAME}_RESOURCES}" "")
auto_test(widget menutheme "" "")
auto_test(widget popupwindowshape "${${BINARY_NAME}_RESOURCES}" "")
if(WIN32)
  target_link_libraries(test_popupwindowshape gdi32 user32)
  add_test(NAME test_popupwindowshape_native
    COMMAND $<TARGET_FILE:test_popupwindowshape> nativeWindowsRegion)
  set_tests_properties(test_popupwindowshape_native PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=windows")
endif()
auto_test(widget notificationpolicy "" "")
auto_test(widget composerheight "${TEST_RESOURCES}" "")
auto_test(widget profileform "${${BINARY_NAME}_RESOURCES}" "mock_library")
auto_test(widget avatarsync "${${BINARY_NAME}_RESOURCES}" "mock_library")
auto_test(widget maskablepixmapwidget "${${BINARY_NAME}_RESOURCES}" "")
auto_test(widget style "${${BINARY_NAME}_RESOURCES}" "")
auto_test(widget sidebar "${${BINARY_NAME}_RESOURCES}" "")
target_sources(test_sidebar PRIVATE src/mainwindow.ui)
auto_test(audio modelassets "" "")

auto_test(audio voicechanger "" "")
auto_test(audio voicerecorder "test/audio/voice_model_worker.qrc" "")
auto_test(widget voicechangercard "${${BINARY_NAME}_RESOURCES}" "mock_library")
auto_test(widget notificationsounds "" "")
auto_test(widget pinnedmessagestore "" "")
auto_test(widget avatareditor "" "")
auto_test(widget toggleswitch "${${BINARY_NAME}_RESOURCES}" "")
auto_test(widget windowgeometrycontroller "" "")
auto_test(platform qtpluginpaths "" "")
if(WIN32)
  auto_test(widget/tool chattexteditfocus "" "" PLATFORM windows)
elseif(UNIX AND NOT APPLE)
  find_program(QTOX_XVFB_RUN xvfb-run)
  if(QTOX_XVFB_RUN)
    auto_test(widget/tool chattexteditfocus "" "" PLATFORM xcb RUNNER "${QTOX_XVFB_RUN}" -a)
  else()
    auto_test(widget/tool chattexteditfocus "" "" PLATFORM xcb)
  endif()
else()
  auto_test(widget/tool chattexteditfocus "" "" PLATFORM cocoa)
endif()
auto_test(widget/tool identicon "" "")
# keep-sorted end

# GUI tests, run only when requested using the offscreen platform.
# These are heavily dependent on specific Qt versions to be pixel-perfect, so
# if they fail with new versions, it's not necessarily a bug.
# TODO(iphydf): Add an easier way to regenerate golden images.
if(GUI_TESTS)
  auto_test(widget loginscreen "${TEST_RESOURCES}" "")
endif()

if(UNIX)
  auto_test(platform posixsignalnotifier "" "")
  auto_test(platform stacktrace "" "")
endif()

auto_test(core untrustedimage "" "")
auto_test(persistence settingsserializer "" "")
if(QT_FEATURE_dbus)
  auto_test(platform desktopnotifybackend "" "")
endif()

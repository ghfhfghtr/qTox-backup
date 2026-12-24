# cmake-format: off
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright © 2019 by The qTox Project Contributors
# Copyright © 2024-2025 The TokTok team
# cmake-format: on

# ##############################################################################
#
# :: CMake configuration
#
# ##############################################################################

cmake_minimum_required(VERSION 3.16)
cmake_policy(VERSION 3.16)

set(CMAKE_MODULE_PATH ${CMAKE_CURRENT_SOURCE_DIR}/cmake)

option(SMILEYS "Enable smileys support (will greatly increase the binary size)"
       ON)
option(PLATFORM_EXTENSIONS
       "Enable platform specific extensions, requires extra dependencies" ON)
set(UPDATE_CHECK ON CACHE BOOL "Enable automatic update check" FORCE)
option(USE_CCACHE "Use ccache when available" ON)
option(SPELL_CHECK "Enable spellcheck support" ON)
option(ASAN "Compile with AddressSanitizer" OFF)
option(TSAN "Compile with ThreadSanitizer" OFF)
option(UBSAN "Compile with UndefinedBehaviorSanitizer" OFF)
option(STRICT_OPTIONS "Error on compile warning, used by CI" OFF)
option(BUILD_TESTING "Enable tests (turn OFF for static builds)" ON)
set(QTOX_ANDROID_DEPS_PREFIX "" CACHE PATH
    "Prefix containing Android cross-compiled pkg-config dependencies")
option(FULLY_STATIC
       "Produce a fully statically linked qTox binary (experimental)" OFF)
option(GUI_TESTS
       "Enable GUI rendering tests, likely tied to a specific Qt version" OFF)
option(
  REPR_RCC
  "Set the version of the Qt resource file format to 1 to help with reproducible builds"
  OFF)

if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE
      Release
      CACHE STRING
            "Options are: None, Debug, Release, RelWithDebInfo, MinSizeRel."
            FORCE)
endif()

if(QTOX_TOXCORE_PREFIX)
  # 两个工作区优先使用各自的定制通信库，避免共享安装目录互相覆盖。
  list(PREPEND CMAKE_PREFIX_PATH "${QTOX_TOXCORE_PREFIX}")
  if(CMAKE_HOST_WIN32)
    set(ENV{PKG_CONFIG_PATH} "${QTOX_TOXCORE_PREFIX}/lib/pkgconfig;$ENV{PKG_CONFIG_PATH}")
  else()
    set(ENV{PKG_CONFIG_PATH} "${QTOX_TOXCORE_PREFIX}/lib/pkgconfig:$ENV{PKG_CONFIG_PATH}")
  endif()
  if(ANDROID AND QTOX_ANDROID_DEPS_PREFIX)
    list(PREPEND CMAKE_PREFIX_PATH "${QTOX_ANDROID_DEPS_PREFIX}")
    if(CMAKE_HOST_WIN32)
      set(ENV{PKG_CONFIG_PATH} "${QTOX_ANDROID_DEPS_PREFIX}/lib/pkgconfig;$ENV{PKG_CONFIG_PATH}")
    else()
      set(ENV{PKG_CONFIG_PATH} "${QTOX_ANDROID_DEPS_PREFIX}/lib/pkgconfig:$ENV{PKG_CONFIG_PATH}")
    endif()
  endif()
elseif(ANDROID)
  message(FATAL_ERROR "Android requires its private QTOX_TOXCORE_PREFIX; desktop or x86 fallback is forbidden")
else()
  set(ENV{PKG_CONFIG_PATH}
      "C:/toxcore/lib/pkgconfig;$ENV{PKG_CONFIG_PATH}"
  )
endif()

# necessary to find openal-soft on mac os
if(APPLE)
  # The /opt version is needed on arm64, but it doesn't harm on x86_64. The
  # /usr/local version is needed on x86_64, but it doesn't harm on arm64.
  set(ENV{PKG_CONFIG_PATH}
      $ENV{PKG_CONFIG_PATH}:/opt/homebrew/opt/openal-soft/lib/pkgconfig:/usr/local/opt/openal-soft/lib/pkgconfig
  )
endif()

execute_process(
  COMMAND brew --prefix qt@6
  OUTPUT_VARIABLE QT_PREFIX_PATH
  OUTPUT_STRIP_TRAILING_WHITESPACE)

project(
  qTox
  VERSION 2612.20
  LANGUAGES CXX)
set(PROJECT_ORG "io.github.qtox")
if(ANDROID)
  set(UPDATE_CHECK ON CACHE BOOL "Android uses signed APK updates" FORCE)
endif()

string(TOLOWER ${PROJECT_NAME} BINARY_NAME)

# C++ standard.
set(CMAKE_CXX_STANDARD 20)

if(CMAKE_CXX_COMPILER_ID MATCHES "Clang")
  set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -fcolor-diagnostics")
endif()

if(ASAN
   OR TSAN
   OR UBSAN)
  set(CMAKE_CXX_FLAGS_DEBUG "${CMAKE_CXX_FLAGS_DEBUG} -fno-omit-frame-pointer")
endif()

if(ASAN)
  set(CMAKE_CXX_FLAGS_DEBUG "${CMAKE_CXX_FLAGS_DEBUG} -fsanitize=address")
  set(CMAKE_LINKER_FLAGS_DEBUG "${CMAKE_LINKER_FLAGS_DEBUG} -fsanitize=address")
endif()

if(TSAN)
  if(ASAN)
    message(FATAL_ERROR "ASAN and TSAN cannot be enabled at the same time")
  endif()
  set(CMAKE_CXX_FLAGS_DEBUG "${CMAKE_CXX_FLAGS_DEBUG} -fsanitize=thread")
  set(CMAKE_LINKER_FLAGS_DEBUG "${CMAKE_LINKER_FLAGS_DEBUG} -fsanitize=thread")
endif()

if(UBSAN)
  if(CMAKE_CXX_COMPILER_ID MATCHES "Clang")
    # Add these to common flags (release and debug), because we can use the
    # runtime-less version via -fsanitize-trap=all below.
    set(CMAKE_CXX_FLAGS
        "${CMAKE_CXX_FLAGS} -fsanitize=undefined,nullability,local-bounds,float-divide-by-zero"
    )
    set(CMAKE_LINKER_FLAGS
        "${CMAKE_LINKER_FLAGS} -fsanitize=undefined,nullability,local-bounds,float-divide-by-zero"
    )
    # In release, reduce attack surface by never calling into a runtime library,
    # and instead just aborting the program on UB.
    set(CMAKE_CXX_FLAGS_RELEASE
        "${CMAKE_CXX_FLAGS_RELEASE} -fsanitize-trap=all")
    set(CMAKE_LINKER_FLAGS_RELEASE
        "${CMAKE_LINKER_FLAGS_RELEASE} -fsanitize-trap=all")
  elseif(CMAKE_CXX_COMPILER_ID MATCHES "GNU")
    set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -fsanitize=undefined")
    set(CMAKE_LINKER_FLAGS "${CMAKE_LINKER_FLAGS} -fsanitize=undefined")
    # This is the GCC version of -fsanitize-trap=all.
    set(CMAKE_CXX_FLAGS_RELEASE
        "${CMAKE_CXX_FLAGS_RELEASE} -fno-sanitize-recover=all")
  else()
    message(
      FATAL_ERROR
        "UBSAN is not supported by the compiler (${CMAKE_CXX_COMPILER_ID})")
  endif()
endif()

# Instruct CMake to run moc automatically when needed.
set(CMAKE_AUTOMOC ON)
# Run resource compilation automatically
set(CMAKE_AUTORCC ON)

# Set resource compilation options.

# Enable maximum compression.
set(AUTORCC_OPTIONS -compress 9)

if(REPR_RCC)
  # Drop the file modification time of source files from generated files to help
  # with reproducible builds. We do not use QFileInfo.lastModified so this has
  # no unwanted side effects.
  set(AUTORCC_OPTIONS ${AUTORCC_OPTIONS} -format-version 1 --compress-algo zlib)
endif()

# Apply resource compilation options.
set(CMAKE_AUTORCC_OPTIONS ${AUTORCC_OPTIONS})

# Emscripten needs -fexceptions at link time.
if(NOT EMSCRIPTEN)
  # Disable exceptions (Qt doesn't use them, we don't need them).
  set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -fno-exceptions")
endif()

# Hardening flags (ASLR, warnings, etc)
set(CMAKE_POSITION_INDEPENDENT_CODE True)

if(NOT WIN32 AND NOT HAIKU)
  set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -fstack-protector-all")
endif()

if(UNIX AND NOT APPLE)
  set(CMAKE_EXE_LINKER_FLAGS "${CMAKE_EXE_LINKER_FLAGS} -Wl,-z,now")
  set(CMAKE_EXE_LINKER_FLAGS "${CMAKE_EXE_LINKER_FLAGS} -Wl,-z,relro")
endif()

add_definitions(-DQT_NO_CAST_FROM_BYTEARRAY)
add_definitions(-DQT_NO_CAST_TO_ASCII)
add_definitions(-DQT_RESTRICTED_CAST_FROM_ASCII)
add_definitions(-DQT_NO_NARROWING_CONVERSIONS_IN_CONNECT)
add_definitions(-DQT_NO_URL_CAST_FROM_STRING)
add_definitions(-DQT_NO_CONTEXTLESS_CONNECT)

# Use ccache when available to speed up builds.
if(CMAKE_CXX_COMPILER_LAUNCHER)
  message(STATUS "Using ${CMAKE_CXX_COMPILER_LAUNCHER} as compiler launcher")
elseif(USE_CCACHE)
  find_program(CCACHE_FOUND ccache)
  if(CCACHE_FOUND)
    set(CMAKE_CXX_COMPILER_LAUNCHER ccache)
    message(STATUS "Using ccache")
  else()
    message(STATUS "Not using ccache (not found)")
  endif()
else()
  message(
    STATUS
      "ccache disabled; set option USE_CCACHE=ON to use ccache if available")
endif()

# Search for headers in current directory.
include_directories(${CMAKE_BINARY_DIR})
include_directories(${CMAKE_SOURCE_DIR})

include(Dependencies)

# ##############################################################################
#
# :: qTox main library sources
#
# ##############################################################################

qt6_wrap_ui(
  ${BINARY_NAME}_FORMS
  src/chatlog/content/filetransferwidget.ui
  src/mainwindow.ui
  src/widget/about/aboutfriendform.ui
  src/widget/form/loadhistorydialog.ui
  src/widget/form/profileform.ui
  src/widget/form/removechatdialog.ui
  src/widget/form/searchsettingsform.ui
  src/widget/form/setpassworddialog.ui
  src/widget/form/settings/aboutsettings.ui
  src/widget/form/settings/advancedsettings.ui
  src/widget/form/settings/avform.ui
  src/widget/form/settings/generalsettings.ui
  src/widget/form/settings/logviewsettings.ui
  src/widget/form/settings/privacysettings.ui
  src/widget/form/settings/userinterfacesettings.ui)

set(${BINARY_NAME}_RESOURCES res.qrc)
if(ANDROID)
  # 安卓资源在构建目录生成，禁止把翻译编译产物写回源码。
  file(MAKE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/translations")
  execute_process(COMMAND "${QT_HOST_PATH}/bin/lrelease.exe" "${CMAKE_CURRENT_SOURCE_DIR}/translations/zh_CN.ts" -qm "${CMAKE_CURRENT_BINARY_DIR}/translations/zh_CN.qm" COMMAND_ERROR_IS_FATAL ANY)
  configure_file("${QT_HOST_PATH}/translations/qtbase_zh_CN.qm" "${CMAKE_CURRENT_BINARY_DIR}/translations/qtbase_zh_CN.qm" COPYONLY)
  file(READ "${CMAKE_CURRENT_SOURCE_DIR}/res.qrc" _android_resources)
  # 绝对磁盘路径仅用于查找文件，资源名称必须与桌面原始清单一致。
  string(REGEX REPLACE "<file>([^<]+)</file>" "<file alias=\"\\1\">\\1</file>" _android_resources "${_android_resources}")
  string(REGEX REPLACE "<file([^>]*)>([^<]+)</file>" "<file\\1>${CMAKE_CURRENT_SOURCE_DIR}/\\2</file>" _android_resources "${_android_resources}")
  foreach(_qm zh_CN.qm qtbase_zh_CN.qm)
    string(REPLACE "${CMAKE_CURRENT_SOURCE_DIR}/translations/${_qm}" "${CMAKE_CURRENT_BINARY_DIR}/translations/${_qm}" _android_resources "${_android_resources}")
  endforeach()
  file(WRITE "${CMAKE_CURRENT_BINARY_DIR}/android-res.qrc" "${_android_resources}")
  set(${BINARY_NAME}_RESOURCES "${CMAKE_CURRENT_BINARY_DIR}/android-res.qrc")
endif()


if(SMILEYS)
  if(NOT SMILEY_PACKS)
    file(
      GLOB SMILEY_QRCS
      RELATIVE ${CMAKE_SOURCE_DIR}
      smileys/*/emoticons.qrc)
    # smileys/$PACK/emoticons.qrc -> $PACK
    set(SMILEY_PACKS "")
    foreach(SMILEY_PACK ${SMILEY_QRCS})
      get_filename_component(SMILEY_PACK ${SMILEY_PACK} DIRECTORY)
      get_filename_component(SMILEY_PACK ${SMILEY_PACK} NAME)
      list(APPEND SMILEY_PACKS ${SMILEY_PACK})
    endforeach()
  endif()
  message(STATUS "Using smiley packs ${SMILEY_PACKS}")

  set(SMILEY_RESOURCES "")
  foreach(SMILEY_PACK ${SMILEY_PACKS})
    set(SMILEY_RESOURCES ${SMILEY_RESOURCES}
                         smileys/${SMILEY_PACK}/emoticons.qrc)
  endforeach()
endif()

set(${BINARY_NAME}_SOURCES
    ${CMAKE_CURRENT_BINARY_DIR}/src/version.cpp
    src/version.h
    src/appmanager.cpp
    src/appmanager.h
    # 【阶段一】updater 自愈：把编进本体的 updater 落地到用户可写目录
    src/updater/updaterland.cpp
    src/updater/installprogressdialog.cpp
    src/updater/installprogressdialog.h
    src/updater/updaterland.h
    src/updater/windowsutf8.h
    src/friendlist.cpp
    src/friendlist.h
    src/conferencelist.cpp
    src/conferencelist.h
    src/ipc.cpp
    src/ipc.h
    src/nexus.cpp
    src/nexus.h
    src/chatlog/chatlinecontent.cpp
    src/chatlog/chatlinecontent.h
    src/chatlog/chatlinecontentproxy.cpp
    src/chatlog/chatlinecontentproxy.h
    src/chatlog/chatline.cpp
    src/chatlog/chatline.h
    src/chatlog/chatlinestorage.cpp
    src/chatlog/chatlinestorage.h
    src/chatlog/chatwidget.cpp
    src/chatlog/chatwidget.h
    # 分页加载：策略中枢（窗口大小/触发阈值集中在此，见文件头职责说明）
    src/chatlog/pagedhistoryloader.cpp
    src/chatlog/pagedhistoryloader.h
    # 分页加载：策略与渲染层的桥接（触发时机/清理渲染行，见文件头职责说明）
    src/chatlog/chatlogpagingbridge.cpp
    src/chatlog/chatlogpagingbridge.h
    src/chatlog/texturegenerator.cpp
    src/chatlog/texturegenerator.h
    src/chatlog/chatmessage.cpp
    src/chatlog/chatmessage.h
    src/chatlog/content/filetransferwidget.cpp
    src/chatlog/content/filetransferwidget.h
    src/chatlog/content/voicemessageplayer.cpp
    src/chatlog/content/voicemessageplayer.h
    src/chatlog/content/typingindicator.cpp
    src/chatlog/content/typingindicator.h
    src/chatlog/content/image.cpp
    src/chatlog/content/image.h
    src/chatlog/content/notificationicon.cpp
    src/chatlog/content/notificationicon.h
    src/chatlog/content/spinner.cpp
    src/chatlog/content/spinner.h
    src/chatlog/content/text.cpp
    src/chatlog/content/text.h
    src/chatlog/content/timestamp.cpp
    src/chatlog/content/timestamp.h
    src/chatlog/content/broken.cpp
    src/chatlog/content/broken.h
    src/chatlog/content/threedotsbutton.cpp
    src/chatlog/content/threedotsbutton.h
    src/chatlog/content/replybutton.cpp
    src/chatlog/content/replybutton.h
    src/chatlog/customtextdocument.cpp
    src/chatlog/customtextdocument.h
    src/chatlog/documentcache.cpp
    src/chatlog/documentcache.h
    src/chatlog/pixmapcache.cpp
    src/chatlog/pixmapcache.h
    src/core/toxfileprogress.cpp
    src/core/toxfileprogress.h
    src/chatlog/textformatter.cpp
    src/chatlog/textformatter.h
    src/core/coreav.cpp
    src/core/coreav.h
    src/core/callqualitycontroller.cpp
    src/core/callqualitycontroller.h
    src/core/remotecontrolmanager.cpp
    src/core/remotecontrolmanager.h
    src/core/sharedfilemanager.cpp
    src/core/sharedfilemanager.h
    src/core/core.cpp
    src/core/corefile.cpp
    src/core/corefile.h
    src/core/core.h
    src/core/toxruntime.cpp
    src/core/toxruntime.h
    src/core/dhtserver.cpp
    src/core/dhtserver.h
    src/core/icoresettings.cpp
    src/core/icoresettings.h
    src/core/icorefriendmessagesender.cpp
    src/core/icorefriendmessagesender.h
    src/core/icoreconferencemessagesender.cpp
    src/core/icoreconferencemessagesender.h
    src/core/icoreconferencequery.cpp
    src/core/icoreconferencequery.h
  # 群组管理组件（按职责拆分：权限判定 / 管理执行 / 隐私与限制）
  src/core/group/grouppermissions.cpp
  src/core/group/grouppermissions.h
  src/core/group/groupmoderation.cpp
  src/core/group/groupmoderation.h
  src/core/group/groupprivacy.cpp
  src/core/group/groupprivacy.h
  src/core/group/grouphealthmonitor.cpp
  src/core/group/grouphealthmonitor.h
  src/core/group/groupprivatemessage.cpp
  src/core/group/groupprivatemessage.h
  src/core/group/groupprivatechat.cpp
  src/core/group/groupprivatechat.h
  src/core/group/groupsynctransport.cpp
  src/core/group/groupsynctransport.h
  src/core/group/grouppeersync.cpp
  src/core/group/grouppeersync.h
  src/core/group/groupsynctransport.cpp
  src/core/group/groupsynctransport.h
  # 群成员枚举 / 重入守卫（同类功能统一走组件，禁止各写裸循环）
  src/core/group/grouppeerenumerator.cpp
  src/core/group/grouppeerenumerator.h
  src/core/group/grouptyping.h
  src/core/group/groupvoicepackets.h
  src/core/group/groupvoicecall.cpp
  src/core/group/groupvoicecall.h
  src/model/typingstate.h
  src/core/group/groupmemberprofile.h
  src/core/group/grouprejoinguard.cpp
  src/core/group/grouprejoinguard.h
  src/widget/form/group/groupcreatedialog.cpp
  src/widget/form/group/groupcreatedialog.h
    src/core/icoreidhandler.cpp
    src/core/icoreidhandler.h
    src/core/toxcall.cpp
    src/core/toxcall.h
    src/core/toxencrypt.cpp
    src/core/toxencrypt.h
    src/persistence/recoveryvault.cpp
    src/persistence/recoveryvault.h
    src/core/toxfile.cpp
    src/core/toxfile.h
    src/core/toxfilepause.h
    src/core/toxid.cpp
    src/core/toxid.h
    src/core/conferenceid.cpp
    src/core/conferenceid.h
    src/core/toxlogger.cpp
    src/core/toxlogger.h
    src/core/toxoptions.cpp
    src/core/toxoptions.h
    src/core/toxpk.cpp
    src/core/toxpk.h
    src/core/chatid.cpp
    src/core/chatid.h
    src/core/untrustedimage.cpp
    src/core/untrustedimage.h
    src/core/toxstring.cpp
    src/core/toxstring.h
    src/model/about/aboutfriend.cpp
    src/model/about/aboutfriend.h
    src/model/about/iaboutfriend.cpp
    src/model/about/iaboutfriend.h
    src/model/chathistory.cpp
  src/model/chatclear.cpp
  src/model/chatclear.h
    src/model/chathistory.h
    src/model/chatmanager.cpp
    src/model/chatmanager.h
    src/model/chatlogitem.cpp
    src/model/chatlogitem.h
    src/model/chatroom/friendchatroom.cpp
    src/model/chatroom/friendchatroom.h
    src/model/chatroom/conferenceroom.cpp
    src/model/chatroom/conferenceroom.h
    src/model/chat.cpp
    src/model/chat.h
    src/model/dialogs/idialogs.cpp
    src/model/dialogs/idialogs.h
    src/model/dialogs/idialogsmanager.h
    src/model/dialogs/idialogsmanager.cpp
    src/model/exiftransform.cpp
    src/model/exiftransform.h
    src/model/friendlist/friendlistmanager.cpp
    src/model/friendlist/friendlistmanager.h
    src/model/friendlist/ifriendlistitem.cpp
    src/model/friendlist/ifriendlistitem.h
    src/model/friendmessagedispatcher.cpp
    src/model/friendmessagedispatcher.h
    src/model/friend.cpp
    src/model/friend.h
    # 网络质量监测共用组件（连接方式/稳定性评估，侧栏信号格与发文件确认共用一份实现）
    src/model/networkqualitymonitor.cpp
    src/model/networkqualitymonitor.h
    src/model/conferenceinvite.cpp
    src/model/conferenceinvite.h
    src/model/conferencemessagedispatcher.cpp
    src/model/conferencemessagedispatcher.h
    src/model/conference.cpp
    src/model/conference.h
    src/model/ibootstraplistgenerator.cpp
    src/model/ibootstraplistgenerator.h
    src/model/ichatlog.h
    src/model/imessagedispatcher.cpp
    src/model/imessagedispatcher.h
    src/model/message.cpp
    src/model/message.h
    src/model/notificationgenerator.cpp
    src/model/notificationgenerator.h
    src/model/profile/iprofileinfo.cpp
    src/model/profile/iprofileinfo.h
    src/model/profile/profileinfo.cpp
    src/model/profile/profileinfo.h
  src/model/messagemergejudge.cpp
  src/model/messagemergejudge.h
  src/model/sessionchatlog.cpp
  src/model/sessionchatlog.h
    src/model/status.cpp
    src/model/status.h
    src/model/toxclientstandards.h
    src/net/bootstrapnodeupdater.cpp
    src/net/bootstrapnodeupdater.h
    src/net/avatarbroadcaster.cpp
    src/net/avatarbroadcaster.h
    src/net/friendcontrolprotocol.cpp
    src/net/friendcontrolprotocol.h
    src/net/toxuri.cpp
    src/net/toxuri.h
    src/net/updatecache.cpp
    src/net/updatecache.h
    src/net/updatecheck.cpp         
    src/net/betachannel.cpp
    src/net/betachannel.h
    src/net/updatecheck.h           
    src/net/updateverify.cpp
    src/net/updateverify.h
    src/net/update_public_key.h
    src/net/updateversion.cpp       
    src/net/updateversion.h         
    src/net/remotecontrolprotocol.cpp
    src/net/remotecontrolprotocol.h
    src/net/sharedfileprotocol.cpp
    src/net/sharedfileprotocol.h
    src/persistence/db/rawdatabase.cpp
    src/persistence/db/rawdatabase.h
    src/persistence/db/rawdatabaseimpl.cpp
    src/persistence/db/rawdatabaseimpl.h
    src/persistence/db/historydiagnostics.h
    src/persistence/db/upgrades/dbupgrader.cpp
    src/persistence/db/upgrades/dbupgrader.h
    src/persistence/db/upgrades/dbto11.h
    src/persistence/db/upgrades/dbto11.cpp
    src/persistence/history.cpp
    src/persistence/history.h
    src/persistence/ifriendsettings.cpp
    src/persistence/ifriendsettings.h
    src/persistence/iconferencesettings.cpp
    src/persistence/iconferencesettings.h
    src/persistence/inotificationsettings.cpp
    src/persistence/inotificationsettings.h
    src/persistence/ismileysettings.cpp
    src/persistence/ismileysettings.h
    src/persistence/offlinemsgengine.cpp
    src/persistence/offlinemsgengine.h
    src/persistence/paths.cpp
    src/persistence/paths.h
    src/persistence/errorlogpath.cpp
    src/persistence/errorlogpath.h
    src/persistence/messageattachmentcleanup.h
    src/persistence/databackupmanager.cpp
    src/persistence/databackupmanager.h
    src/persistence/favoritesmanager.cpp
    src/persistence/favoritesmanager.h
    src/persistence/profile.cpp
    src/persistence/profile.h
    src/persistence/profilelocker.cpp
    src/persistence/profilelocker.h
    src/persistence/serialize.cpp
    src/persistence/serialize.h
    src/persistence/settings.cpp
    src/persistence/settings.h
    src/persistence/settingsserializer.cpp
    src/persistence/settingsserializer.h
    src/persistence/globalsettingsupgrader.cpp
    src/persistence/globalsettingsupgrader.h
    src/persistence/groupinfomanager.cpp
    src/persistence/groupinfomanager.h
    src/persistence/messageeditmanager.cpp
    src/persistence/messageeditmanager.h
    src/persistence/personalsettingsupgrader.cpp
    src/persistence/personalsettingsupgrader.h
    src/persistence/smileypack.cpp
    src/persistence/smileypack.h
    src/persistence/toxsave.cpp
    src/persistence/toxsave.h
    src/platform/autorun.h
    src/platform/autorun_osx.cpp
    src/platform/autorun_win.cpp
    src/platform/autorun_xdg.cpp
    src/platform/camera/directshow.cpp
    src/platform/camera/directshow.h
    src/platform/camera/v4l2.cpp
    src/platform/camera/v4l2.h
    src/platform/capslock.h
    src/platform/capslock_osx.cpp
    src/platform/capslock_win.cpp
    src/platform/capslock_x11.cpp
    src/platform/desktop_notifications/desktopnotify.cpp
    src/platform/desktop_notifications/desktopnotify.h
    src/platform/desktop_notifications/desktopnotifybackend_dbus.cpp
    src/platform/desktop_notifications/desktopnotifybackend_noop.cpp
    src/platform/desktop_notifications/desktopnotifybackend.h
    src/platform/globalhotkey.cpp
    src/platform/globalhotkey.h
    src/platform/folderopener.cpp
    src/platform/folderopener.h
    src/widget/tool/notificationpolicy.h
    src/platform/posixsignalnotifier.cpp
    src/platform/posixsignalnotifier.h
    src/platform/qtpluginpaths.cpp
    src/platform/qtpluginpaths.h
    src/platform/screenshot_dbus.cpp
    src/platform/screenshot.cpp
    src/platform/screenshot.h
    src/platform/remotecontrol/remoteinputbackend.h
    src/platform/remotecontrol/remoteinput_win.cpp
    src/platform/remotecontrol/remoteinput_linux.cpp
    src/platform/remotecontrol/remoteinput_osx.cpp
    src/platform/remotecontrol/remoteinput_android.cpp
    src/platform/stacktrace.cpp
    src/platform/stacktrace.h
    src/platform/windowcapture.cpp
    src/platform/windowcapture.h
    src/platform/timer.h
    src/platform/timer_osx.cpp
    src/platform/timer_win.cpp
    src/platform/timer_x11.cpp
    src/platform/x11_display.cpp
    src/video/cameradevice.cpp
    src/video/cameradevice.h
    src/video/camerasource.cpp
    src/video/camerasource.h
    src/video/corevideosource.cpp
    src/video/corevideosource.h
    src/video/ivideosettings.cpp
    src/video/ivideosettings.h
    src/video/netcamview.cpp
    src/video/netcamview.h
    src/video/videowindow.cpp
    src/video/videowindow.h
    src/video/scopedavdictionary.cpp
    src/video/scopedavdictionary.h
    src/video/videoframe.cpp
    src/video/videoframe.h
    src/video/videomode.cpp
    src/video/videomode.h
    src/video/videosource.cpp
    src/video/videosource.h
    src/video/videosurface.cpp
    src/video/videosurface.h
    src/widget/about/aboutfriendform.cpp
    src/widget/about/aboutfriendform.h
    src/widget/categorywidget.cpp
    src/widget/categorywidget.h
    src/widget/chatformheader.cpp
    src/widget/chatformheader.h
    src/widget/circlewidget.cpp
    src/widget/circlewidget.h
    src/widget/commondialogs.cpp
    src/widget/commondialogs.h
    src/widget/contentdialog.cpp
    src/widget/contentdialog.h
    src/widget/contentdialogmanager.cpp
    src/widget/contentdialogmanager.h
src/widget/contentlayout.cpp
  src/widget/contentlayout.h
  # 转发功能组件（按职责拆分：类型/取条目快照/目标枚举/发送/对话框）
  src/widget/forward/forwardtypes.cpp
  src/widget/forward/forwardtypes.h
  src/widget/forward/forwardentry.cpp
  src/widget/forward/forwardentry.h
  src/widget/forward/forwardtargets.cpp
  src/widget/forward/forwardtargets.h
  src/widget/forward/forwarddispatcher.cpp
  src/widget/forward/forwarddispatcher.h
  src/widget/forward/forwarddialog.cpp
  src/widget/forward/forwarddialog.h
  src/widget/disappearingmessagepanel.cpp
    src/widget/disappearingmessagepanel.h
    src/widget/disappearingmessagepopup.cpp
    src/widget/disappearingmessagepopup.h
    src/widget/avatareditor.cpp
    src/widget/avatareditor.h
    src/widget/clickableframe.cpp
    src/widget/clickableframe.h
    src/widget/roundedframe.cpp
    src/widget/roundedframe.h
    src/widget/emoticonswidget.cpp
    src/widget/emoticonswidget.h
    src/widget/flowlayout.cpp
    src/widget/flowlayout.h
    src/widget/imagepreviewwidget.h
    src/widget/imagepreviewwidget.cpp
    src/widget/searchform.cpp
    src/widget/searchform.h
    src/widget/searchtypes.h
    src/widget/form/addfriendform.cpp
    src/widget/form/addfriendform.h
    src/widget/form/chatform.cpp
    src/widget/form/chatform.h
    src/widget/form/favoritesdialog.cpp
    src/widget/form/favoritesdialog.h
    src/widget/form/filesform.cpp
    src/widget/form/filesform.h
    src/widget/form/sharedcabinetform.cpp
    src/widget/form/sharedcabinetform.h
    src/widget/form/filetransferlist.h
    src/widget/menu/contextmenu.cpp
    src/widget/menu/menumetrics.cpp
    src/widget/menu/menumetrics.h
  src/widget/menu/texteditmenu.cpp
  src/widget/menu/texteditmenu.h
  src/widget/menu/contextmenu.h
  src/widget/form/genericchatform.cpp
    src/widget/form/genericchatform.h
    src/widget/form/conferencefileform.cpp
    src/widget/form/conferencefileform.h
    src/widget/form/conferenceform.cpp
    src/widget/form/conferenceform.h
    src/widget/form/conferenceinviteform.cpp
    src/widget/form/conferenceinviteform.h
    src/widget/form/conferenceinvitewidget.cpp
    src/widget/form/conferenceinvitewidget.h
    src/widget/form/loadhistorydialog.cpp
    src/widget/form/loadhistorydialog.h
    src/widget/form/mediapreviewdialog.cpp
    src/widget/form/mediapreviewdialog.h
    src/widget/form/groupinfopage.cpp
    src/widget/form/groupinfopage.h
    src/widget/form/friendinfopage.cpp
    src/widget/form/friendinfopage.h
    src/widget/form/profileform.cpp
    src/widget/form/profileform.h
    src/widget/form/searchsettingsform.cpp
    src/widget/form/searchsettingsform.h
    src/widget/form/setpassworddialog.cpp
    src/widget/form/setpassworddialog.h
    src/widget/form/settings/aboutform.cpp
    src/widget/form/settings/aboutform.h
    src/widget/form/settings/advancedform.cpp
    src/widget/form/settings/advancedform.h
    src/widget/form/settings/avform.cpp
    src/widget/form/settings/avform.h
    src/widget/form/settings/generalform.cpp
    src/widget/form/settings/generalform.h
    src/widget/form/settings/genericsettings.cpp
    src/widget/form/settings/genericsettings.h
    src/widget/form/settings/logviewform.cpp
    src/widget/form/settings/logviewform.h
    src/widget/form/settings/privacyform.cpp
    src/widget/form/settings/privacyform.h
    src/widget/form/settings/textcompose.cpp
    src/widget/form/settings/textcompose.h
    src/widget/form/settings/userinterfaceform.h
    src/widget/form/settings/userinterfaceform.cpp
src/widget/form/settings/verticalonlyscroller.cpp
src/widget/form/settings/verticalonlyscroller.h
src/widget/form/settings/toggleswitch.cpp
src/widget/form/settings/toggleswitch.h
    src/widget/form/settingswidget.cpp
    src/widget/form/settingswidget.h
    src/widget/form/relaynodedialog.cpp
    src/widget/form/relaynodedialog.h
    src/widget/form/tabcompleter.cpp
    src/widget/form/tabcompleter.h
    src/widget/friendlistlayout.cpp
    src/widget/friendlistlayout.h
    src/widget/friendlistwidget.cpp
    src/widget/friendlistwidget.h
    src/widget/friendwidget.cpp
    src/widget/friendwidget.h
    src/widget/genericchatitemlayout.cpp
    src/widget/genericchatitemlayout.h
    src/widget/genericchatitemwidget.cpp
    src/widget/genericchatitemwidget.h
    src/widget/genericchatroomwidget.cpp
    src/widget/genericchatroomwidget.h
    src/widget/conferencewidget.cpp
    src/widget/conferencewidget.h
    src/widget/loginscreen.cpp
    src/widget/loginscreen.h
    src/widget/maskablepixmapwidget.cpp
    src/widget/maskablepixmapwidget.h
    src/widget/notificationsounds.cpp
    src/widget/notificationsounds.h
    src/widget/notificationedgewidget.cpp
    src/widget/notificationedgewidget.h
    src/widget/notificationscrollarea.cpp
    src/widget/notificationscrollarea.h
    src/widget/passwordedit.cpp
    src/widget/passwordedit.h
    src/widget/popup.cpp
    src/widget/popup.h
    src/widget/qrwidget.cpp
    src/widget/qrwidget.h
    src/widget/splitterrestorer.cpp
    src/widget/splitterrestorer.h
    src/widget/style.cpp
    src/widget/style.h
    src/widget/tool/abstractscreenshotgrabber.cpp
    src/widget/tool/abstractscreenshotgrabber.h
    src/widget/tool/activatedialog.cpp
    src/widget/tool/activatedialog.h
    src/widget/tool/adjustingscrollarea.cpp
    src/widget/tool/adjustingscrollarea.h
    src/widget/tool/attachmenubutton.cpp
    src/widget/tool/attachmenubutton.h
    src/widget/tool/autothemeswitcher.cpp
    src/widget/tool/autothemeswitcher.h
    src/widget/tool/imessageboxmanager.h
    src/widget/tool/imessageboxmanager.cpp
    src/widget/tool/messageboxmanager.cpp
    src/widget/tool/messageboxmanager.h
    src/widget/tool/callconfirmwidget.cpp
    src/widget/tool/callconfirmwidget.h
    src/widget/tool/chattextedit.cpp
    src/widget/tool/betaaccesscard.cpp
    src/widget/tool/betaaccesscard.h
    src/widget/tool/composerheightcontroller.cpp
    src/widget/tool/composerheightcontroller.h
    src/widget/tool/chatbackgroundlayer.cpp
    src/widget/tool/chatbackgroundlayer.h
    src/widget/tool/edgealignedseparator.cpp
    src/widget/tool/edgealignedseparator.h
    src/widget/tool/themedcomboarrow.cpp
    src/widget/tool/themedcomboarrow.h
    src/widget/tool/combopopuplayout.cpp
    src/widget/tool/combopopuplayout.h
    src/widget/tool/hoverscrollbar.cpp
    src/widget/tool/hoverscrollbar.h
    src/widget/tool/roundedinputsurface.cpp
    src/widget/tool/roundedinputsurface.h
    src/widget/tool/popupwindowshape.cpp
    src/widget/tool/popupwindowshape.h
    src/widget/tool/themeshimmer.cpp
    src/widget/tool/themeshimmer.h
    src/widget/tool/glassmaterial.h
    src/widget/tool/chatbackgroundselector.cpp
    src/widget/tool/chatbackgroundselector.h
    src/widget/tool/pinnedmessagestore.h
    src/widget/tool/groupvoicecallpanel.cpp
    src/widget/tool/groupvoicecallpanel.h
    src/widget/tool/chattextedit.h
    src/widget/tool/combopopupfilter.cpp
    src/widget/tool/combopopupfilter.h
    # 输入框光标导航与高度规则（独立组件，供各输入框共用）
    src/widget/tool/inputboxnav.cpp
    src/widget/tool/inputboxnav.h
    # 联系人状态灯样式（独立组件，忙碌/离线靠形状区分）
    src/widget/tool/statusdotstyle.cpp
    src/widget/tool/statusdotstyle.h
    # 未读闪动共用驱动（托盘图标与列表头像共用一个闪动定时器）
    src/widget/tool/avatarflashdriver.cpp
    src/widget/tool/avatarflashdriver.h
    # 侧栏信号强度格（手机信号条样式，按网络质量评估结果点亮）
    src/widget/tool/signalbarswidget.cpp
    src/widget/tool/signalbarswidget.h
    src/widget/tool/croppinglabel.cpp
    src/widget/tool/croppinglabel.h
    src/widget/tool/flyoutoverlaywidget.cpp
    src/widget/tool/flyoutoverlaywidget.h
    src/widget/tool/identicon.cpp
    src/widget/tool/identicon.h
    src/widget/tool/discreteslider.h
    src/widget/tool/roundhandleslider.h
    src/widget/tool/movablewidget.cpp
    src/widget/tool/movablewidget.h
    src/widget/tool/profileimporter.cpp
    src/widget/tool/profileimporter.h
    src/widget/tool/recursivesignalblocker.cpp
    src/widget/tool/recursivesignalblocker.h
    src/widget/tool/removechatdialog.cpp
    src/widget/tool/removechatdialog.h
    src/widget/tool/screengrabberchooserrectitem.cpp
    src/widget/tool/screengrabberchooserrectitem.h
    src/widget/tool/screengrabberoverlayitem.cpp
    src/widget/tool/screengrabberoverlayitem.h
    src/widget/tool/screenshotgrabber.cpp
    src/widget/tool/screenshotgrabber.h
    src/widget/tool/toolboxgraphicsitem.cpp
    src/widget/tool/toolboxgraphicsitem.h
    src/widget/tool/imageviewer.cpp
    src/widget/tool/imageviewer.h
    src/widget/translator.cpp
    src/widget/translator.h
    src/widget/widget.cpp
  src/widget/sidebar/countbadge.h
  src/widget/sidebar/countbadge.cpp
  src/widget/sidebar/navrailbutton.h
  src/widget/sidebar/navrailbutton.cpp
  src/widget/sidebar/navrail.h
  src/widget/sidebar/navrail.cpp
  src/widget/sidebar/navrailactions.h
  src/widget/sidebar/navrailactions.cpp
  src/widget/sidebar/navrailcontroller.h
  src/widget/sidebar/navrailcontroller.cpp
  src/widget/sidebar/edgehotzone.h
  src/widget/sidebar/edgehotzone.cpp
  src/widget/sidebar/sidebarcontainer.h
  src/widget/sidebar/sidebarcontainer.cpp
    src/widget/widget.h
    src/widget/updatedialog.cpp
    src/widget/updatedialog.h
    src/widget/windowgeometrycontroller.cpp
    src/widget/windowgeometrycontroller.h
    src/audio/voicechanger/modelassets.cpp
    src/audio/voicechanger/modelassets.h
    src/audio/voicechanger/modeljob.cpp
    src/audio/voicechanger/modeljob.h
    src/audio/voicechanger/voicechanger.cpp
    src/audio/voicechanger/voicechanger.h
    src/widget/form/settings/voicechangercard.cpp
    src/widget/form/settings/voicechangercard.h
    src/widget/voicerecorder.cpp
    src/widget/voicerecorder.h)

if(${CMAKE_SYSTEM_NAME} MATCHES "Windows")
  set(${BINARY_NAME}_RESOURCES ${${BINARY_NAME}_RESOURCES}
                               platform/windows/qtox.rc)
endif()

add_definitions(-DQT_MESSAGELOGCONTEXT=1)

if(AVFOUNDATION_FOUND)
  set(${BINARY_NAME}_SOURCES
      ${${BINARY_NAME}_SOURCES} src/platform/camera/avfoundation.mm
      src/platform/camera/avfoundation.h)
endif()

if(${UPDATE_CHECK})
  add_definitions(-DUPDATE_CHECK_ENABLED=1)
  message(STATUS "Using update check")
else()
  message(STATUS "NOT using update check")
endif()

if(MINGW)
  string(TOLOWER "${CMAKE_BUILD_TYPE}" CMAKE_BUILD_TYPE_LOWER)
  if(CMAKE_BUILD_TYPE_LOWER MATCHES debug)
    # Allows wine to display source code file names and line numbers on crash in
    # its backtrace
    set(CMAKE_CXX_FLAGS "${CMAKE_CXX_FLAGS} -gdwarf-2")
  endif()
endif()

# the compiler flags for compiling C++ sources
message(STATUS "CMAKE_CXX_FLAGS: " ${CMAKE_CXX_FLAGS})

# Interface library to propagate code coverage flags if enabled
add_library(coverage_config INTERFACE)
option(CODE_COVERAGE "Enable coverage reporting" OFF)
if(CODE_COVERAGE AND CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
  target_compile_options(coverage_config INTERFACE -O0 -g --coverage)
  if(CMAKE_VERSION VERSION_GREATER_EQUAL 3.13)
    target_link_options(coverage_config INTERFACE --coverage)
  else()
    target_link_libraries(coverage_config INTERFACE --coverage)
  endif()
endif()

link_libraries(coverage_config)

# Android-only mobile UI palette. Desktop builds must never compile these
# sources, so they are appended only when targeting Android.
if(ANDROID)
  list(APPEND ${BINARY_NAME}_SOURCES src/widget/mobile/mobilecontacts.cpp src/widget/mobile/mobilecontacts.h src/widget/mobilepalette.cpp
                                     src/widget/mobilepalette.h src/widget/mobile/mobileloginform.cpp src/widget/mobile/mobileloginform.h src/widget/mobile/mobilepermissions.cpp src/widget/mobile/mobilepermissions.h src/platform/camera/androidcamera.cpp src/platform/camera/androidcamera.h)
endif()

add_subdirectory(util)
add_subdirectory(audio)
add_subdirectory(translations)
add_subdirectory(cmake/warnings)

add_library(${BINARY_NAME}_static STATIC ${${BINARY_NAME}_FORMS}
                                         ${${BINARY_NAME}_SOURCES})
target_link_libraries(${BINARY_NAME}_static ${CMAKE_REQUIRED_LIBRARIES}
                      ${ALL_LIBRARIES} coverage_config android_stubs)

target_link_libraries(${BINARY_NAME}_static qtox::warnings)
target_link_libraries(${BINARY_NAME}_static util_library)
target_link_libraries(${BINARY_NAME}_static audio_library)
target_link_libraries(${BINARY_NAME}_static translations_library)

if(WIN32)
  # iphlpapi: toxcore 的 LAN_discovery 在 Windows 上调用 GetAdaptersInfo，
  # 静态链接 toxcore 时必须显式补上，否则链接期报 undefined reference。
  # 记在静态库的 INTERFACE 上：qtox.exe 与全部测试目标都会继承，
  # 且排在 toxcore 之后（静态库符号解析要求库顺序），避免重复散落到各处。
  target_link_libraries(${BINARY_NAME}_static iphlpapi)
endif()

# 更新签名验证需要 OpenSSL libcrypto（RSA 验签）。
if(OPENSSL_FOUND)
  target_link_libraries(${BINARY_NAME}_static ${OPENSSL_LIBRARIES})
  target_compile_definitions(${BINARY_NAME}_static PRIVATE QTOX_HAVE_OPENSSL)
endif()

if(COMMAND qt_policy)
  # set QTP0002 policy: target properties that specify Android-specific paths
  # may contain generator expressions
  qt_policy(SET QTP0002 NEW)
endif()

add_library(android_stubs INTERFACE)
if(ANDROID)
  target_link_options(android_stubs INTERFACE -Wl,-z,max-page-size=16384)
  target_link_libraries(android_stubs INTERFACE log android z dl camera2ndk mediandk)
endif()

qt_add_executable(${BINARY_NAME} WIN32 MACOSX_BUNDLE
                  ${${BINARY_NAME}_RESOURCES} ${SMILEY_RESOURCES} src/main.cpp)

# ---- 【阶段一】updater 自愈资源 ----
# 阶段一只替换 qtox.exe 一个文件, 装不进新的 updater.exe / updater.sh, 阶段二的
# package 全量包就永远自动不起来(旧 updater 只会把安装包当主程序覆盖写坏)。
# 所以把 updater 本体编进 qtox.exe, 启动时由 src/updater/updaterland.cpp 自愈落地
# 到用户可写目录, 阶段一升上来即带着新 updater。
#
# updater.exe / bspatch.exe 是 tools/build_win_tools.ps1 的产物, 且被 .gitignore 的
# *.exe 忽略, 因此不写死进 res.qrc(否则干净检出会因 qrc 引用不存在的文件而配置失败),
# 改为 configure 时按"文件是否存在"收集: 有就编进去, 没有就跳过并告警(优雅降级)。
set(UPDATER_SELFHEAL_FILES "")
foreach(_upd_rel "src/updater/updater.sh")
  if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/${_upd_rel}")
    list(APPEND UPDATER_SELFHEAL_FILES "${CMAKE_CURRENT_SOURCE_DIR}/${_upd_rel}")
  endif()
endforeach()
if(WIN32)
  set(QTOX_WIN_TOOLS_DIR "${CMAKE_CURRENT_SOURCE_DIR}/tools/win-tools" CACHE PATH "Windows 更新助手构建目录")
  foreach(_upd_name "updater.exe" "bspatch.exe")
    if(EXISTS "${QTOX_WIN_TOOLS_DIR}/${_upd_name}")
      list(APPEND UPDATER_SELFHEAL_FILES "${QTOX_WIN_TOOLS_DIR}/${_upd_name}")
    else()
      message(FATAL_ERROR "缺少本次更新助手：${QTOX_WIN_TOOLS_DIR}/${_upd_name}")
    endif()
  endforeach()
else()
  # Linux: bspatch 是可选的。updater.sh 自己会退到 /usr/bin/bspatch 查找, 但系统没装
  # bsdiff 时增量包会直接报错而不退全量, 所以构建者若手上有 bspatch, 用
  # -DUPDATER_BSPATCH_LINUX=/path/to/bspatch 指过来就会被落地到 updater.sh 旁边
  # (updater.sh 的第一优先查找位)。默认空 = 不嵌, 靠系统。
  if(UPDATER_BSPATCH_LINUX AND EXISTS "${UPDATER_BSPATCH_LINUX}")
    list(APPEND UPDATER_SELFHEAL_FILES "${UPDATER_BSPATCH_LINUX}")
  endif()
endif()

if(UPDATER_SELFHEAL_FILES)
  # 版本标记: 落地目录里的 updater.ver 与此不一致就重新落地, 省掉每次启动算哈希的开销
  set(_upd_ver "${CMAKE_CURRENT_BINARY_DIR}/updater.ver")
  file(WRITE "${_upd_ver}" "${PROJECT_VERSION}\n")
  set(UPDATER_SELFHEAL_FILES ${UPDATER_SELFHEAL_FILES} "${_upd_ver}")

  # 资源里用平铺别名(updater.exe / updater.sh / bspatch.exe / updater.ver),
  # 落地时不必再拼原目录层级
  foreach(_upd_abs ${UPDATER_SELFHEAL_FILES})
    get_filename_component(_upd_alias "${_upd_abs}" NAME)
    set_source_files_properties("${_upd_abs}" PROPERTIES QT_RESOURCE_ALIAS
                                                        "${_upd_alias}")
  endforeach()
  qt_add_resources(${BINARY_NAME} "updater_selfheal"
                   PREFIX "/updater"
                   BASE "${CMAKE_CURRENT_SOURCE_DIR}"
                   FILES ${UPDATER_SELFHEAL_FILES})
  get_filename_component(_upd_ver_name "${_upd_ver}" NAME)
  set_source_files_properties("${_upd_ver}" PROPERTIES QT_RESOURCE_ALIAS
                                                  "${_upd_ver_name}")
  message(STATUS "【阶段一】updater 自愈资源已编入 (${CMAKE_CURRENT_SOURCE_DIR} 下 ${UPDATER_SELFHEAL_FILES})")
else()
  message(WARNING "【阶段一】未找到 updater 本体, 自愈资源为空 —— 阶段二 package 全量包将无法自动安装")
endif()

target_link_libraries(
  ${BINARY_NAME} PRIVATE ${BINARY_NAME}_static ${CMAKE_REQUIRED_LIBRARIES}
                         ${ALL_LIBRARIES} android_stubs)
# Windows: dbghelp for symbol resolution in crash handler
# iphlpapi: toxcore 的 LAN_discovery 在 Windows 上调用 GetAdaptersInfo（静态链接 toxcore 时需显式补上）
if(WIN32)
  target_link_libraries(${BINARY_NAME} PRIVATE dbghelp iphlpapi)
endif()
if(ANDROID)
  file(GLOB QTOX_ANDROID_RUNTIME_LIBS "${QTOX_TOXCORE_PREFIX}/lib/*.so")
  set_target_properties(${BINARY_NAME} PROPERTIES QT_ANDROID_TARGET_SDK_VERSION 35 QT_ANDROID_MIN_SDK_VERSION 29
    QT_ANDROID_PACKAGE_SOURCE_DIR "${CMAKE_CURRENT_SOURCE_DIR}/platform/android/mobile"
    QT_ANDROID_EXTRA_LIBS "${QTOX_ANDROID_RUNTIME_LIBS}")
endif()

if(FULLY_STATIC)
  target_link_options(${BINARY_NAME} PRIVATE -static-pie)
endif()

if(EMSCRIPTEN)
  target_link_options(${BINARY_NAME} PRIVATE -sASYNCIFY -lidbfs.js)

  # Turn off testing, because there's no offscreen plugin.
  message(STATUS "Disabling testing for Emscripten")
  set(BUILD_TESTING OFF)
endif()

if(BUILD_TESTING)
  include(Testing)
endif()
include(Installation)
include(Package)

if(DEFINED ENV{IN_NIX_SHELL})
  # the qtox binary must be "wrapped" to find the Qt platform plugin and other
  # dependencies at runtime
  add_custom_command(
    TARGET ${BINARY_NAME}
    POST_BUILD
    COMMAND nix-shell "${CMAKE_CURRENT_SOURCE_DIR}" --run "wrapQtApp ${BINARY_NAME}")
endif()

# 【自定义修改】单线程运行 AUTOMOC/AUTORCC，避免并发 moc 在部分环境下崩溃
set_property(GLOBAL PROPERTY AUTOMOC_PARALLEL 1)
set_property(GLOBAL PROPERTY AUTORCC_PARALLEL 1)

# cmake-format: off
# SPDX-License-Identifier: GPL-3.0-or-later
# Copyright © 2020 by The qTox Project Contributors
# Copyright © 2024-2025 The TokTok team
# cmake-format: on

# Edit this list if translations are added
# 【2026-10-10 裁剪】只保留 zh_CN。
#
# 语言在 src/persistence/settings.cpp:67 已硬编码为 zh_CN（kFixedTranslation），
# 设置页不再有语言选项，其余语言永远不会被加载，属纯占空间。
#
# 【注意·不能连 zh_CN 一起删】zh_CN.ts 有 1209 条译文，其中约 1188 条的
# <source> 仍是英文（例如 Audio/Video、Default resolution、Playback device）。
# 这些是代码里 tr("...") 调用后由 zh_CN.qm 在运行时翻成中文的，
# 删掉会让音视频设置等界面直接变回英文。zh_CN 是"半内置"翻译，不可移除。
qt6_add_translation(
  translations_FILES
  zh_CN.ts)

# Generate a resource file which contains all translation files
function(generate_translation_resource)
  file(
    WRITE "${CMAKE_CURRENT_BINARY_DIR}/translations.qrc.in"
    "<!DOCTYPE RCC>
    <RCC version=\"1.0\">
      <qresource prefix=\"/translations\">
    ")
  foreach(qm ${translations_FILES})
    get_filename_component(qm_name ${qm} NAME)
    file(APPEND "${CMAKE_CURRENT_BINARY_DIR}/translations.qrc.in"
         "    <file alias=\"${qm_name}\">${qm}</file>\n")
  endforeach(qm)
  file(
    APPEND "${CMAKE_CURRENT_BINARY_DIR}/translations.qrc.in"
    "  </qresource>
    </RCC>
    ")
endfunction()

generate_translation_resource()
configure_file(${CMAKE_CURRENT_BINARY_DIR}/translations.qrc.in
               ./translations.qrc COPYONLY)

add_library(translations_library STATIC
            ${CMAKE_CURRENT_BINARY_DIR}/translations.qrc)

# An explicit dependency is needed or AUTORCC will run before the translation
# files are created
set_target_properties(translations_library PROPERTIES AUTOGEN_TARGET_DEPENDS
                                                      "${translations_FILES}")

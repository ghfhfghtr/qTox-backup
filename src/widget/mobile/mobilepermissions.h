/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include <functional>
class QObject;
namespace MobilePermissions {
bool ensure(QObject* context,bool microphone,bool camera,std::function<void()> retry);
}

/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include "src/video/videomode.h"
#include <QPair>
#include <QString>
#include <QVector>
namespace AndroidCamera {
QVector<QPair<QString,QString>> devices();
QVector<VideoMode> modes(const QString& index);
bool sensorOrientation(const QString& index,int& degrees,bool& front);
}

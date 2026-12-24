/* SPDX-License-Identifier: GPL-3.0-or-later */
#pragma once
#include <cstdint>
namespace MobileFrameRotation {
inline int degrees(int sensorDegrees,int displayDegrees,bool front) {
    return (sensorDegrees + (front ? displayDegrees : -displayDegrees) + 360) % 360;
}
inline void rotatePlane(const uint8_t* source,int sourceStride,int width,int height,
                        uint8_t* target,int targetStride,int rotation) {
    for(int y=0;y<height;++y)for(int x=0;x<width;++x) {
        int dx=x,dy=y;
        if(rotation==90){dx=height-1-y;dy=x;}
        else if(rotation==180){dx=width-1-x;dy=height-1-y;}
        else if(rotation==270){dx=y;dy=width-1-x;}
        target[dy*targetStride+dx]=source[y*sourceStride+x];
    }
}
}

/* SPDX-License-Identifier: GPL-3.0-or-later */
#include "androidcamera.h"
#include <camera/NdkCameraManager.h>
#include <camera/NdkCameraMetadata.h>
#include <media/NdkImage.h>
#include <QObject>
#include <memory>
namespace {
using Manager=std::unique_ptr<ACameraManager,decltype(&ACameraManager_delete)>;
using Ids=std::unique_ptr<ACameraIdList,decltype(&ACameraManager_deleteCameraIdList)>;
using Metadata=std::unique_ptr<ACameraMetadata,decltype(&ACameraMetadata_free)>;
}
QVector<QPair<QString,QString>> AndroidCamera::devices(){
    QVector<QPair<QString,QString>> result;Manager manager(ACameraManager_create(),ACameraManager_delete);
    ACameraIdList* raw=nullptr;if(!manager || ACameraManager_getCameraIdList(manager.get(),&raw)!=ACAMERA_OK)return result;
    Ids ids(raw,ACameraManager_deleteCameraIdList);
    for(int index=0;index<ids->numCameras;++index){
        ACameraMetadata* data=nullptr;QString label=QObject::tr("摄像头 %1").arg(index+1);bool front=false;
        if(ACameraManager_getCameraCharacteristics(manager.get(),ids->cameraIds[index],&data)==ACAMERA_OK){
            Metadata metadata(data,ACameraMetadata_free);ACameraMetadata_const_entry entry{};
            if(ACameraMetadata_getConstEntry(metadata.get(),ACAMERA_LENS_FACING,&entry)==ACAMERA_OK && entry.count){
                front=entry.data.u8[0]==ACAMERA_LENS_FACING_FRONT;
                label=front?QObject::tr("前置摄像头 %1").arg(index+1):QObject::tr("后置摄像头 %1").arg(index+1);
            }
        }
        const QPair<QString,QString> camera{QString::number(index),label};
        if(front)result.prepend(camera);else result.append(camera);
    }
    return result;
}
bool AndroidCamera::sensorOrientation(const QString& name,int& degrees,bool& front){
    bool valid=false;const int index=name.toInt(&valid);if(!valid || index<0)return false;
    Manager manager(ACameraManager_create(),ACameraManager_delete);ACameraIdList* raw=nullptr;
    if(!manager || ACameraManager_getCameraIdList(manager.get(),&raw)!=ACAMERA_OK)return false;
    Ids ids(raw,ACameraManager_deleteCameraIdList);if(index>=ids->numCameras)return false;
    ACameraMetadata* data=nullptr;if(ACameraManager_getCameraCharacteristics(manager.get(),ids->cameraIds[index],&data)!=ACAMERA_OK)return false;
    Metadata metadata(data,ACameraMetadata_free);ACameraMetadata_const_entry sensor{},facing{};
    if(ACameraMetadata_getConstEntry(metadata.get(),ACAMERA_SENSOR_ORIENTATION,&sensor)!=ACAMERA_OK || !sensor.count)return false;
    if(ACameraMetadata_getConstEntry(metadata.get(),ACAMERA_LENS_FACING,&facing)!=ACAMERA_OK || !facing.count)return false;
    degrees=sensor.data.i32[0];front=facing.data.u8[0]==ACAMERA_LENS_FACING_FRONT;return true;
}
QVector<VideoMode> AndroidCamera::modes(const QString& name){
    QVector<VideoMode> result;bool valid=false;const int index=name.toInt(&valid);if(!valid || index<0)return result;
    Manager manager(ACameraManager_create(),ACameraManager_delete);ACameraIdList* raw=nullptr;
    if(!manager || ACameraManager_getCameraIdList(manager.get(),&raw)!=ACAMERA_OK)return result;
    Ids ids(raw,ACameraManager_deleteCameraIdList);if(index>=ids->numCameras)return result;
    ACameraMetadata* data=nullptr;if(ACameraManager_getCameraCharacteristics(manager.get(),ids->cameraIds[index],&data)!=ACAMERA_OK)return result;
    Metadata metadata(data,ACameraMetadata_free);ACameraMetadata_const_entry entry{};
    float fps=0;
    if(ACameraMetadata_getConstEntry(metadata.get(),ACAMERA_CONTROL_AE_AVAILABLE_TARGET_FPS_RANGES,&entry)==ACAMERA_OK){
        for(unsigned i=0;i+1<entry.count;i+=2){const int low=entry.data.i32[i],high=entry.data.i32[i+1];if(low<=30 && high>0)fps=qMax(fps,float(qMin(30,high)));}
    }
    if(fps<=0)fps=30;
    if(ACameraMetadata_getConstEntry(metadata.get(),ACAMERA_SCALER_AVAILABLE_STREAM_CONFIGURATIONS,&entry)!=ACAMERA_OK)return result;
    for(unsigned i=0;i+3<entry.count;i+=4){
        if(entry.data.i32[i]!=AIMAGE_FORMAT_YUV_420_888 || entry.data.i32[i+3]!=0)continue;
        const int width=entry.data.i32[i+1],height=entry.data.i32[i+2];
        if(width>0 && height>0 && width<=1920 && height<=1920)result.append(VideoMode(width,height,0,0,fps));
    }
    return result;
}

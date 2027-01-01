// Native NDK Camera2 bridge for OneWin10 takeover mode (runs directly against cameraserver without system_server).
#include <android/log.h>
#include <camera/NdkCameraDevice.h>
#include <camera/NdkCameraManager.h>
#include <camera/NdkCameraMetadata.h>
#include <camera/NdkCaptureRequest.h>
#include <jni.h>
#include <media/NdkImage.h>
#include <media/NdkImageReader.h>

#include <atomic>
#include <cstring>
#include <mutex>
#include <sstream>
#include <string>
#include <vector>

#define LOGI(...) __android_log_print(ANDROID_LOG_INFO, "OneWin10.Cam", __VA_ARGS__)
#define LOGE(...) __android_log_print(ANDROID_LOG_ERROR, "OneWin10.Cam", __VA_ARGS__)

namespace {
JavaVM* g_vm = nullptr;
jclass g_pictures_cls = nullptr;
jmethodID g_pictures_put = nullptr;

std::mutex g_mu;
ACameraManager* g_mgr = nullptr;
ACameraDevice* g_dev = nullptr;
AImageReader* g_reader = nullptr;
ANativeWindow* g_win = nullptr;
ACaptureSessionOutputContainer* g_out_container = nullptr;
ACaptureSessionOutput* g_out = nullptr;
ACameraOutputTarget* g_target = nullptr;
ACaptureRequest* g_req = nullptr;
ACameraCaptureSession* g_session = nullptr;
std::string g_back_id;
std::string g_front_id;
std::atomic<int> g_stream{0};
std::atomic<jlong> g_mem{0};

void on_disconnected(void*, ACameraDevice*) { LOGI("Camera disconnected"); }
void on_error(void*, ACameraDevice*, int err) { LOGE("Camera device error: %d", err); }
void on_closed(void*, ACameraCaptureSession*) { LOGI("Session closed"); }
void on_ready(void*, ACameraCaptureSession*) {}
void on_active(void*, ACameraCaptureSession*) {}

void on_image(void*, AImageReader* reader) {
    AImage* img = nullptr;
    if (AImageReader_acquireLatestImage(reader, &img) != AMEDIA_OK || !img) return;
    jlong mem = g_mem.load();
    int stream = g_stream.load();
    if (mem == 0 || !g_vm || !g_pictures_cls || !g_pictures_put) {
        AImage_delete(img);
        return;
    }

    int32_t w = 0, h = 0;
    int64_t ts = 0;
    AImage_getWidth(img, &w);
    AImage_getHeight(img, &h);
    AImage_getTimestamp(img, &ts);

    uint8_t *yData = nullptr, *uData = nullptr, *vData = nullptr;
    int yLen = 0, uLen = 0, vLen = 0;
    int32_t yRow = 0, uvRow = 0, uvStep = 1;
    if (AImage_getPlaneData(img, 0, &yData, &yLen) == AMEDIA_OK &&
        AImage_getPlaneData(img, 1, &uData, &uLen) == AMEDIA_OK &&
        AImage_getPlaneData(img, 2, &vData, &vLen) == AMEDIA_OK) {
        AImage_getPlaneRowStride(img, 0, &yRow);
        AImage_getPlaneRowStride(img, 1, &uvRow);
        AImage_getPlanePixelStride(img, 1, &uvStep);

        JNIEnv* env = nullptr;
        bool attached = false;
        if (g_vm->GetEnv(reinterpret_cast<void**>(&env), JNI_VERSION_1_6) == JNI_EDETACHED) {
            if (g_vm->AttachCurrentThread(&env, nullptr) == JNI_OK) attached = true;
        }
        if (env && yData && uData && vData && yLen > 0 && uLen > 0 && vLen > 0) {
            jobject yBuf = env->NewDirectByteBuffer(yData, yLen);
            jobject uBuf = env->NewDirectByteBuffer(uData, uLen);
            jobject vBuf = env->NewDirectByteBuffer(vData, vLen);
            if (yBuf && uBuf && vBuf) {
                env->CallStaticBooleanMethod(
                    g_pictures_cls, g_pictures_put,
                    mem, stream, static_cast<jlong>(ts), w, h,
                    yBuf, uBuf, vBuf, yRow, uvRow, uvStep, JNI_FALSE);
            }
            if (yBuf) env->DeleteLocalRef(yBuf);
            if (uBuf) env->DeleteLocalRef(uBuf);
            if (vBuf) env->DeleteLocalRef(vBuf);
            if (env->ExceptionCheck()) env->ExceptionClear();
        }
        if (attached) g_vm->DetachCurrentThread();
    }
    AImage_delete(img);
}

void stop_locked() {
    g_mem.store(0);
    if (g_session) { ACameraCaptureSession_stopRepeating(g_session); ACameraCaptureSession_close(g_session); g_session = nullptr; }
    if (g_req) { ACaptureRequest_free(g_req); g_req = nullptr; }
    if (g_target) { ACameraOutputTarget_free(g_target); g_target = nullptr; }
    if (g_out) { ACaptureSessionOutput_free(g_out); g_out = nullptr; }
    if (g_out_container) { ACaptureSessionOutputContainer_free(g_out_container); g_out_container = nullptr; }
    if (g_dev) { ACameraDevice_close(g_dev); g_dev = nullptr; }
    if (g_reader) { AImageReader_delete(g_reader); g_reader = nullptr; g_win = nullptr; }
}
}  // namespace

extern "C" JNIEXPORT jint JNI_OnLoad(JavaVM* vm, void*) {
    g_vm = vm;
    JNIEnv* env = nullptr;
    if (vm->GetEnv(reinterpret_cast<void**>(&env), JNI_VERSION_1_6) == JNI_OK && env) {
        jclass local = env->FindClass("run/w10m/app/Pictures");
        if (local) {
            g_pictures_cls = reinterpret_cast<jclass>(env->NewGlobalRef(local));
            g_pictures_put = env->GetStaticMethodID(
                g_pictures_cls, "put",
                "(JIJIILjava/nio/ByteBuffer;Ljava/nio/ByteBuffer;Ljava/nio/ByteBuffer;IIIZ)Z");
            env->DeleteLocalRef(local);
        }
        if (env->ExceptionCheck()) env->ExceptionClear();
    }
    return JNI_VERSION_1_6;
}

extern "C" JNIEXPORT jstring JNICALL Java_run_w10m_app_TakeoverCam_probe(JNIEnv* env, jclass) {
    std::lock_guard<std::mutex> lk(g_mu);
    if (!g_mgr) g_mgr = ACameraManager_create();
    if (!g_mgr) return env->NewStringUTF("");

    ACameraIdList* list = nullptr;
    if (ACameraManager_getCameraIdList(g_mgr, &list) != ACAMERA_OK || !list) {
        return env->NewStringUTF("");
    }
    g_back_id.clear();
    g_front_id.clear();
    int back_angle = 90, front_angle = 270;
    for (int i = 0; i < list->numCameras; ++i) {
        const char* id = list->cameraIds[i];
        ACameraMetadata* meta = nullptr;
        if (ACameraManager_getCameraCharacteristics(g_mgr, id, &meta) != ACAMERA_OK || !meta) continue;
        ACameraMetadata_const_entry facing{}, orient{};
        if (ACameraMetadata_getConstEntry(meta, ACAMERA_LENS_FACING, &facing) == ACAMERA_OK && facing.count > 0) {
            int angle = 90;
            if (ACameraMetadata_getConstEntry(meta, ACAMERA_SENSOR_ORIENTATION, &orient) == ACAMERA_OK && orient.count > 0) {
                angle = orient.data.i32[0];
            }
            if (facing.data.u8[0] == ACAMERA_LENS_FACING_BACK && g_back_id.empty()) {
                g_back_id = id;
                back_angle = angle;
            } else if (facing.data.u8[0] == ACAMERA_LENS_FACING_FRONT && g_front_id.empty()) {
                g_front_id = id;
                front_angle = angle;
            }
        }
        ACameraMetadata_free(meta);
    }
    ACameraManager_deleteCameraIdList(list);

    int count = (!g_back_id.empty() ? 1 : 0) + (!g_front_id.empty() ? 1 : 0);
    std::ostringstream ss;
    ss << "C " << count;
    if (!g_back_id.empty()) ss << "; 0 " << back_angle << " 1280x720 640x480";
    if (!g_front_id.empty()) ss << "; 1 " << front_angle << " 1280x720 640x480";
    LOGI("Probed NDK cameras: %s (back=%s front=%s)", ss.str().c_str(), g_back_id.c_str(), g_front_id.c_str());
    return env->NewStringUTF(ss.str().c_str());
}

extern "C" JNIEXPORT jboolean JNICALL Java_run_w10m_app_TakeoverCam_start(
    JNIEnv*, jclass, jint front, jint width, jint height, jint stream, jlong memPtr) {
    std::lock_guard<std::mutex> lk(g_mu);
    stop_locked();
    if (!g_mgr) g_mgr = ACameraManager_create();
    const std::string& id = (front ? g_front_id : g_back_id);
    if (!g_mgr || id.empty()) {
        LOGE("No NDK camera for front=%d", front);
        return JNI_FALSE;
    }

    if (AImageReader_new(width, height, AIMAGE_FORMAT_YUV_420_888, 3, &g_reader) != AMEDIA_OK || !g_reader) {
        LOGE("AImageReader_new failed (%dx%d)", width, height);
        return JNI_FALSE;
    }
    static AImageReader_ImageListener listener{nullptr, on_image};
    AImageReader_setImageListener(g_reader, &listener);
    if (AImageReader_getWindow(g_reader, &g_win) != AMEDIA_OK || !g_win) {
        stop_locked();
        return JNI_FALSE;
    }

    static ACameraDevice_StateCallbacks devCb{nullptr, on_disconnected, on_error};
    camera_status_t st = ACameraManager_openCamera(g_mgr, id.c_str(), &devCb, &g_dev);
    if (st != ACAMERA_OK || !g_dev) {
        LOGE("ACameraManager_openCamera(%s) failed: %d", id.c_str(), st);
        stop_locked();
        return JNI_FALSE;
    }

    if (ACaptureSessionOutputContainer_create(&g_out_container) != ACAMERA_OK ||
        ACaptureSessionOutput_create(g_win, &g_out) != ACAMERA_OK ||
        ACaptureSessionOutputContainer_add(g_out_container, g_out) != ACAMERA_OK) {
        stop_locked();
        return JNI_FALSE;
    }

    static ACameraCaptureSession_stateCallbacks sessCb{nullptr, on_closed, on_ready, on_active};
    st = ACameraDevice_createCaptureSession(g_dev, g_out_container, &sessCb, &g_session);
    if (st != ACAMERA_OK || !g_session) {
        LOGE("createCaptureSession failed: %d", st);
        stop_locked();
        return JNI_FALSE;
    }

    if (ACameraDevice_createCaptureRequest(g_dev, TEMPLATE_PREVIEW, &g_req) != ACAMERA_OK ||
        ACameraOutputTarget_create(g_win, &g_target) != ACAMERA_OK ||
        ACaptureRequest_addTarget(g_req, g_target) != ACAMERA_OK) {
        stop_locked();
        return JNI_FALSE;
    }

    g_stream.store(stream);
    g_mem.store(memPtr);
    st = ACameraCaptureSession_setRepeatingRequest(g_session, nullptr, 1, &g_req, nullptr);
    if (st != ACAMERA_OK) {
        LOGE("setRepeatingRequest failed: %d", st);
        stop_locked();
        return JNI_FALSE;
    }
    LOGI("NDK camera %s streaming %dx%d (stream=%d)", id.c_str(), width, height, stream);
    return JNI_TRUE;
}

extern "C" JNIEXPORT void JNICALL Java_run_w10m_app_TakeoverCam_stop(JNIEnv*, jclass) {
    std::lock_guard<std::mutex> lk(g_mu);
    stop_locked();
}

#include "WebViewBridge.h"
#include "../core/Batch.h"
#include "core/FontRenderer.h"
#include <android/log.h>

#define TAG  "WebViewBridge"
#include "foundation/Log.h"   // LOGI/LOGD compiled out; LOGW/LOGE -> files/logs/engine.log
#define LOGI(...) ((void)0)
#define LOGE(...) Log_write(ANDROID_LOG_ERROR, TAG, __VA_ARGS__)

void WebViewBridge::setJVM(JavaVM* vm, jobject act) {
    jvm = vm;
    JNIEnv* env = getEnv();
    if(!env) return;
    activity = env->NewGlobalRef(act);

    jclass cls = env->GetObjectClass(activity);
    mid_create   = env->GetMethodID(cls, "webCreate",   "(IIII)V");
    mid_show     = env->GetMethodID(cls, "webShow",     "()V");
    mid_hide     = env->GetMethodID(cls, "webHide",     "()V");
    mid_loadUrl  = env->GetMethodID(cls, "webLoadUrl",  "(Ljava/lang/String;)V");
    mid_loadHtml = env->GetMethodID(cls, "webLoadHtml", "(Ljava/lang/String;)V");
    mid_evalJS   = env->GetMethodID(cls, "webEvalJS",   "(Ljava/lang/String;)V");
    mid_setRect  = env->GetMethodID(cls, "webSetRect",  "(IIII)V");
    env->DeleteLocalRef(cls);
}

JNIEnv* WebViewBridge::getEnv() {
    if(!jvm) return nullptr;
    JNIEnv* env = nullptr;
    jvm->GetEnv((void**)&env, JNI_VERSION_1_6);
    if(!env) jvm->AttachCurrentThread((void**)&env, nullptr);
    return env;
}

void WebViewBridge::ensureCreated() {
    if(created) return;
    JNIEnv* env = getEnv();
    if(!env || !activity || !mid_create) return;
    // Must create WebView on UI thread — call webCreate which uses runOnUiThread internally
    env->CallVoidMethod(activity, mid_create,
                        (jint)x, (jint)y, (jint)w, (jint)h);
    created = true;
    LOGI("WebView created at %.0f,%.0f %.0fx%.0f", x, y, w, h);
}

void WebViewBridge::updateRect() {
    JNIEnv* env = getEnv();
    if(!env || !activity || !mid_setRect) return;
    env->CallVoidMethod(activity, mid_setRect,
                        (jint)x, (jint)y, (jint)w, (jint)h);
}

void WebViewBridge::loadUrl(const std::string& url) {
    ensureCreated();
    JNIEnv* env = getEnv();
    if(!env || !activity || !mid_loadUrl) return;
    jstring s = env->NewStringUTF(url.c_str());
    env->CallVoidMethod(activity, mid_loadUrl, s);
    env->DeleteLocalRef(s);
}

void WebViewBridge::loadHtml(const std::string& html) {
    ensureCreated();
    JNIEnv* env = getEnv();
    if(!env || !activity || !mid_loadHtml) return;
    jstring s = env->NewStringUTF(html.c_str());
    env->CallVoidMethod(activity, mid_loadHtml, s);
    env->DeleteLocalRef(s);
}

void WebViewBridge::show() {
    ensureCreated();
    updateRect();
    JNIEnv* env = getEnv();
    if(!env || !activity || !mid_show) return;
    env->CallVoidMethod(activity, mid_show);
    // webVisible is set to true by Java callback via notifyShown()
    // but set it here too as fallback
    webVisible = true;
}

void WebViewBridge::hide() {
    JNIEnv* env = getEnv();
    if(!env || !activity || !mid_hide) return;
    env->CallVoidMethod(activity, mid_hide);
    webVisible = false;
}

void WebViewBridge::evaluateJS(const std::string& js) {
    JNIEnv* env = getEnv();
    if(!env || !activity || !mid_evalJS) return;
    jstring s = env->NewStringUTF(js.c_str());
    env->CallVoidMethod(activity, mid_evalJS, s);
    env->DeleteLocalRef(s);
}

void WebViewBridge::draw() {
    if(!visible) return;
    if(webVisible) return; // WebView covers this area, nothing to draw

    // Draw placeholder
    View::draw();
    Color tc = Color(0.4f, 0.4f, 0.4f, alpha);
    std::string label = "WebView";
    float tw = gFont.measureWidth(label.c_str());
    gFont.drawText(label.c_str(),
                   x + (w - tw) * 0.5f,
                   y + (h + gFont.lineHeight()) * 0.5f,
                   tc, baseLayer() + 1);
}

bool WebViewBridge::onTouch(float tx, float ty) {
    if(!visible || webVisible) return false;
    if(contains(tx, ty)) { show(); return true; }
    return false;
}

WebViewBridge::~WebViewBridge() {
    JNIEnv* env = getEnv();
    if(env && activity) env->DeleteGlobalRef(activity);
}

#pragma once
#include "View.h"
#include <jni.h>
#include <string>

// WebViewBridge wraps an Android WebView overlay.
// The actual WebView is created/managed in Java; this class calls into Java via JNI.
// In the GL scene it draws a placeholder rect while the WebView is hidden.
class WebViewBridge : public View {
public:
    VIEW_COVARIANT(WebViewBridge)
    bool  webVisible = false;
    Color placeholderColor = Color::hex(0x1A1A2E);

    void setJVM(JavaVM* vm, jobject activity);

    void loadUrl (const std::string& url);
    void loadHtml(const std::string& html);
    void show();
    void hide();
    void evaluateJS(const std::string& js);

    void draw()             override;
    bool onTouch(float, float) override;

    ~WebViewBridge();

private:
    JavaVM*  jvm      = nullptr;
    jobject  activity = nullptr;  // global ref
    jmethodID mid_create   = nullptr;
    jmethodID mid_show     = nullptr;
    jmethodID mid_hide     = nullptr;
    jmethodID mid_loadUrl  = nullptr;
    jmethodID mid_loadHtml = nullptr;
    jmethodID mid_evalJS   = nullptr;
    jmethodID mid_setRect  = nullptr;

    bool  created = false;

    JNIEnv* getEnv();
    void    ensureCreated();
    void    updateRect();
};

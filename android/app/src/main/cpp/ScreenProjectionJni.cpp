#include <dlfcn.h>
#include <jni.h>
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>

namespace {

JavaVM* vm;
jclass projectionClass;
jmethodID commandMethod;
jmethodID readMethod;
using Result = void (*)(const char*, int, int);
Result didSelect;

class Environment {
public:
    Environment()
    {
        if (vm->GetEnv(reinterpret_cast<void**>(&env), JNI_VERSION_1_6) == JNI_EDETACHED)
            attached = vm->AttachCurrentThread(&env, nullptr) == JNI_OK;
    }
    ~Environment()
    {
        if (attached)
            vm->DetachCurrentThread();
    }
    JNIEnv* env = nullptr;
private:
    bool attached = false;
};

void command(const char* id, const char* verb, const char* requester)
{
    Environment thread;
    auto* env = thread.env;
    if (!env)
        return;
    auto key = env->NewStringUTF(id);
    auto action = env->NewStringUTF(verb);
    auto origin = env->NewStringUTF(requester);
    env->CallStaticVoidMethod(projectionClass, commandMethod, key, action, origin);
    if (env->ExceptionCheck())
        env->ExceptionClear();
    env->DeleteLocalRef(origin);
    env->DeleteLocalRef(action);
    env->DeleteLocalRef(key);
}

int readFrame(const char* id, unsigned char* pixels, int width, int height, int stride, bool bgra)
{
    Environment thread;
    auto* env = thread.env;
    if (!env)
        return -1;
    auto key = env->NewStringUTF(id);
    auto destination = env->NewDirectByteBuffer(pixels, static_cast<jlong>(height) * stride);
    int result = env->CallStaticIntMethod(projectionClass, readMethod, key, destination, width, height, stride, static_cast<jboolean>(bgra));
    if (env->ExceptionCheck()) {
        env->ExceptionClear();
        result = -1;
    }
    env->DeleteLocalRef(destination);
    env->DeleteLocalRef(key);
    return result;
}

} // namespace

void RegisterScreenProjection(JNIEnv* env)
{
    if (projectionClass)
        return;
    auto library = dlopen("libWPEWebKit-2.0.so", RTLD_NOW | RTLD_NOLOAD);
    if (!library)
        return;
    using Register = void (*)(decltype(&command), decltype(&readFrame));
    auto install = reinterpret_cast<Register>(dlsym(library, "webkit_summit_android_screen_callbacks"));
    didSelect = reinterpret_cast<Result>(dlsym(library, "webkit_summit_android_screen_result"));
    dlclose(library);
    if (!install || !didSelect)
        return;
    env->GetJavaVM(&vm);
    auto type = env->FindClass("works/airos/summit/extensions/ScreenProjection");
    if (!type)
        return;
    commandMethod = env->GetStaticMethodID(type, "command", "(Ljava/lang/String;Ljava/lang/String;Ljava/lang/String;)V");
    readMethod = env->GetStaticMethodID(type, "read", "(Ljava/lang/String;Ljava/nio/ByteBuffer;IIIZ)I");
    if (commandMethod && readMethod) {
        projectionClass = static_cast<jclass>(env->NewGlobalRef(type));
        install(command, readFrame);
    }
    env->DeleteLocalRef(type);
}

extern "C" JNIEXPORT void JNICALL Java_works_airos_summit_extensions_ScreenProjection_result(JNIEnv* env, jclass, jstring key, jint width, jint height)
{
    if (!didSelect || !key)
        return;
    const char* id = env->GetStringUTFChars(key, nullptr);
    if (id) {
        didSelect(id, width, height);
        env->ReleaseStringUTFChars(key, id);
    }
}

extern "C" JNIEXPORT jboolean JNICALL Java_works_airos_summit_extensions_ScreenProjection_copyPixels(JNIEnv* env, jclass,
    jobject source, jint width, jint height, jint stride, jint pixelStride, jobject target,
    jint targetWidth, jint targetHeight, jint targetStride, jboolean bgra)
{
    if (!source || !target || width <= 0 || height <= 0 || targetWidth <= 0 || targetHeight <= 0 || pixelStride < 4)
        return false;
    int64_t sourceRow = int64_t(width - 1) * pixelStride + 4;
    int64_t targetRow = int64_t(targetWidth) * 4;
    if (stride < sourceRow || targetStride < targetRow
        || env->GetDirectBufferCapacity(source) < int64_t(height - 1) * stride + sourceRow
        || env->GetDirectBufferCapacity(target) < int64_t(targetHeight - 1) * targetStride + targetRow)
        return false;
    const auto* src = static_cast<const uint8_t*>(env->GetDirectBufferAddress(source));
    auto* dst = static_cast<uint8_t*>(env->GetDirectBufferAddress(target));
    if (!src || !dst)
        return false;
    int drawWidth = targetWidth;
    int drawHeight = targetHeight;
    if (int64_t(width) * targetHeight > int64_t(height) * targetWidth)
        drawHeight = std::max<int64_t>(1, int64_t(targetWidth) * height / width);
    else
        drawWidth = std::max<int64_t>(1, int64_t(targetHeight) * width / height);
    int left = (targetWidth - drawWidth) / 2;
    int top = (targetHeight - drawHeight) / 2;
    for (int y = 0; y < targetHeight; ++y) {
        auto* out = dst + int64_t(y) * targetStride;
        if (y < top || y >= top + drawHeight || drawWidth != targetWidth) {
            for (int x = 0; x < targetWidth; ++x) {
                auto* pixel = out + int64_t(x) * 4;
                pixel[0] = pixel[1] = pixel[2] = 0;
                pixel[3] = 255;
            }
        }
        if (y < top || y >= top + drawHeight)
            continue;
        const auto* row = src + (int64_t(y - top) * height / drawHeight) * stride;
        out += int64_t(left) * 4;
        if (!bgra && width == drawWidth && pixelStride == 4) {
            std::memcpy(out, row, static_cast<size_t>(drawWidth) * 4);
            continue;
        }
        for (int x = 0; x < drawWidth; ++x) {
            const auto* pixel = row + (int64_t(x) * width / drawWidth) * pixelStride;
            out[0] = pixel[bgra ? 2 : 0];
            out[1] = pixel[1];
            out[2] = pixel[bgra ? 0 : 2];
            out[3] = 255;
            out += 4;
        }
    }
    return true;
}

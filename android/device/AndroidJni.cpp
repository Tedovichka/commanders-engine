// The Android app: the Java VM of the engine's process. The classes of the app are found at JNI_OnLoad, on a thread of
// Java whose class loader is the app's: a thread of the engine finds only the system's classes by itself.
#include "AndroidJni.h"

#include <android/log.h>

#include <cstring>
#include <map>
#include <mutex>
#include <string>

namespace
{
JavaVM* theVm = nullptr;
std::mutex theClassesMutex;
std::map<std::string, jclass> theClasses;
const char* const APP_CLASSES[] = { "EngineService", "EngineFonts" };
} // namespace

extern "C" JNIEXPORT jint JNI_OnLoad(JavaVM* vm, void*)
{
	theVm = vm;
	JNIEnv* env = nullptr;
	if (vm->GetEnv(reinterpret_cast<void**>(&env), JNI_VERSION_1_6) != JNI_OK)
		return JNI_ERR;
	for (const char* name : APP_CLASSES)
	{
		const std::string path = std::string("net/commandersonline/app/") + name;
		jclass found = env->FindClass(path.c_str());
		if (found == nullptr)
		{
			env->ExceptionClear();
			__android_log_print(ANDROID_LOG_ERROR, "CommandersEngine", "JNI: no class %s", path.c_str());
			continue;
		}
		theClasses[name] = static_cast<jclass>(env->NewGlobalRef(found));
		env->DeleteLocalRef(found);
	}
	return JNI_VERSION_1_6;
}

void AndroidJni_attachThread(const char* name)
{
	JNIEnv* env = nullptr;
	if (theVm == nullptr || theVm->GetEnv(reinterpret_cast<void**>(&env), JNI_VERSION_1_6) == JNI_OK)
		return;
	JavaVMAttachArgs args = { JNI_VERSION_1_6, name, nullptr };
	theVm->AttachCurrentThread(&env, &args);
}

JNIEnv* AndroidJni_env()
{
	JNIEnv* env = nullptr;
	if (theVm == nullptr)
		return nullptr;
	if (theVm->GetEnv(reinterpret_cast<void**>(&env), JNI_VERSION_1_6) != JNI_OK)
	{
		JavaVMAttachArgs args = { JNI_VERSION_1_6, "CommandersEngineHelper", nullptr };
		theVm->AttachCurrentThread(&env, &args);
	}
	return env;
}

jclass AndroidJni_appClass(const char* name)
{
	std::lock_guard<std::mutex> lock(theClassesMutex);
	const auto found = theClasses.find(name);
	return found != theClasses.end() ? found->second : nullptr;
}

void AndroidJni_engineEnded(int code)
{
	JNIEnv* env = AndroidJni_env();
	jclass service = AndroidJni_appClass("EngineService");
	if (env == nullptr || service == nullptr)
		return;
	jmethodID ended = env->GetStaticMethodID(service, "engineEnded", "(I)V");
	if (ended != nullptr)
		env->CallStaticVoidMethod(service, ended, code);
	if (env->ExceptionCheck())
		env->ExceptionClear();
}

// The Android app's shell: the Java side of the app's process (ShellBridge.java of android/app), reached through JNI from
// the shell's code of native/shell (Shell.cpp and the rest) and its Android parts here.
#pragma once

#include <jni.h>

#include <string>
#include <vector>

namespace android_shell
{
/// The JNIEnv of this thread, which joins the Java VM when it is one of the shell's own.
JNIEnv* env();
/// The class ShellBridge, found when the library loaded.
jclass bridgeClass();
/// A static method of ShellBridge.
jmethodID method(const char* name, const char* signature);

jstring toJava(JNIEnv* env, const std::string& text);
std::string fromJava(JNIEnv* env, jstring text);
jobjectArray toJava(JNIEnv* env, const std::vector<std::string>& texts);
/// Clears and logs an exception of Java; true when there was one.
bool failed(JNIEnv* env);
} // namespace android_shell

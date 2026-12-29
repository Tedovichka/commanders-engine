// The Android app: the Java side of the engine's process (EngineService, EngineFonts of android/app), reached through JNI
// from the engine's threads (AndroidJni.cpp).
#pragma once

#include <jni.h>

/// The thread joins the Java VM under the name, once; its JNIEnv from then on.
void AndroidJni_attachThread(const char* name);
JNIEnv* AndroidJni_env();
/// A class of the app, found by the class loader of the app at JNI_OnLoad: net/commandersonline/app/<name>.
jclass AndroidJni_appClass(const char* name);
/// The engine ended with the code: EngineService ends the process, which the shell sees.
void AndroidJni_engineEnded(int code);

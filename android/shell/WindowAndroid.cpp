// The shell's window on Android (Shell.h's NativeWindow): the Activity of the app with the lobby's WebView over the game's
// SurfaceView (ShellBridge.java). The game's Surface is always the Activity's; the WebView hides while a match shows.
#include "AndroidShellJni.h"

#include "Platform.h"
#include "Shell.h"

#include <android/log.h>

using namespace android_shell;

namespace
{
class AndroidWindow : public NativeWindow
{
public:
	explicit AndroidWindow(webview::webview&) {}

	void setUp(const std::vector<std::string>& origins, bool debug) override
	{
		JNIEnv* e = env();
		jmethodID id = method("setUp", "([Ljava/lang/String;Z)V");
		if (e == nullptr || id == nullptr)
			return;
		jobjectArray array = toJava(e, origins);
		e->CallStaticVoidMethod(bridgeClass(), id, array, debug ? JNI_TRUE : JNI_FALSE);
		failed(e);
		e->DeleteLocalRef(array);
	}

	std::string pageOrigin() override { return callString("pageOrigin"); }

	void mapGameFiles(const shell::GameFolder& game) override
	{
		JNIEnv* e = env();
		jmethodID id = method("mapGameFiles", "(Ljava/lang/String;Ljava/lang/String;)V");
		if (e == nullptr || id == nullptr)
			return;
		jstring zh = toJava(e, shell::narrow(game.zeroHour));
		jstring generals = toJava(e, shell::narrow(game.generals));
		e->CallStaticVoidMethod(bridgeClass(), id, zh, generals);
		failed(e);
		e->DeleteLocalRef(zh);
		e->DeleteLocalRef(generals);
	}

	std::string gameFilesBase(const char* which) override
	{
		JNIEnv* e = env();
		jmethodID id = method("gameFilesBase", "(Ljava/lang/String;)Ljava/lang/String;");
		if (e == nullptr || id == nullptr)
			return std::string();
		jstring name = toJava(e, which);
		jstring base = static_cast<jstring>(e->CallStaticObjectMethod(bridgeClass(), id, name));
		failed(e);
		const std::string out = fromJava(e, base);
		e->DeleteLocalRef(name);
		if (base != nullptr)
			e->DeleteLocalRef(base);
		return out;
	}

	void screenshot(const std::wstring&) override {}

	/// The game brought into the app's storage through the system's pickers (the Zero Hour folder or its zip), once: the
	/// folder of the copy, or none when the player chose nothing. From a thread of the shell; the pickers run in the Activity.
	std::wstring chooseFolder(const std::wstring&) override { return shell::widen(callString("chooseFolder")); }

	void place(shell::EngineHost::Window what) override
	{
		JNIEnv* e = env();
		jmethodID id = method("place", "(I)V");
		if (e == nullptr || id == nullptr)
			return;
		e->CallStaticVoidMethod(bridgeClass(), id, static_cast<jint>(what));
		failed(e);
	}

	void screenSize(int& width, int& height) override
	{
		width = height = 0;
		JNIEnv* e = env();
		jmethodID id = method("gameSize", "()[I");
		if (e == nullptr || id == nullptr)
			return;
		jintArray size = static_cast<jintArray>(e->CallStaticObjectMethod(bridgeClass(), id));
		failed(e);
		if (size == nullptr)
			return;
		jint values[2] = {};
		e->GetIntArrayRegion(size, 0, 2, values);
		e->DeleteLocalRef(size);
		width = values[0];
		height = values[1];
	}

	/// The words of the help of the keys of the fingers, for the Activity's keys (TouchHelp.java).
	void setTouchHelp(const std::string& texts) override
	{
		JNIEnv* e = env();
		jmethodID id = method("setTouchHelp", "(Ljava/lang/String;)V");
		if (e == nullptr || id == nullptr)
			return;
		jstring text = toJava(e, texts);
		e->CallStaticVoidMethod(bridgeClass(), id, text);
		failed(e);
		e->DeleteLocalRef(text);
	}

	/// The engine draws on the Activity's Surface, which ShellBridge hands it: no window of its own to embed.
	std::string engineParent() override { return std::string(); }
	void embedEngine(shell::EngineHost*, uint32_t, uint32_t) override {}
	/// The app is always over the whole screen.
	void setFullscreen(bool) override {}

private:
	static std::string callString(const char* name)
	{
		JNIEnv* e = env();
		jmethodID id = method(name, "()Ljava/lang/String;");
		if (e == nullptr || id == nullptr)
			return std::string();
		jstring text = static_cast<jstring>(e->CallStaticObjectMethod(bridgeClass(), id));
		failed(e);
		const std::string out = fromJava(e, text);
		if (text != nullptr)
			e->DeleteLocalRef(text);
		return out;
	}
};
} // namespace

std::unique_ptr<NativeWindow> makeNativeWindow(webview::webview& view)
{
	return std::unique_ptr<NativeWindow>(new AndroidWindow(view));
}

void showFatal(const std::string& text)
{
	__android_log_print(ANDROID_LOG_ERROR, "CommandersShell", "%s", text.c_str());
}

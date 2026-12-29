// The Android app's shell (libshell.so): the JNI of ShellBridge.java, and webview::webview over the app's WebView. The shell
// itself is native/shell's Shell.cpp, set up once for the Activity (startAndroidShell), whose looper runs it.
#include "AndroidShellJni.h"

#include "GameZip.h"
#include "Platform.h"
#include "webview/webview.h"

#include <android/log.h>

#include <deque>
#include <map>
#include <mutex>

void startAndroidShell(webview::webview& view, const std::string& url, const std::wstring& game, const std::wstring& userData,
	int width, int height, bool debug);
void androidGameImported();

namespace android_shell
{
namespace
{
JavaVM* theVm = nullptr;
jclass theBridge = nullptr;
} // namespace

JNIEnv* env()
{
	JNIEnv* result = nullptr;
	if (theVm == nullptr)
		return nullptr;
	if (theVm->GetEnv(reinterpret_cast<void**>(&result), JNI_VERSION_1_6) != JNI_OK)
	{
		JavaVMAttachArgs args = { JNI_VERSION_1_6, "CommandersShell", nullptr };
		theVm->AttachCurrentThread(&result, &args);
	}
	return result;
}

jclass bridgeClass()
{
	return theBridge;
}

jmethodID method(const char* name, const char* signature)
{
	JNIEnv* e = env();
	jmethodID id = e != nullptr && theBridge != nullptr ? e->GetStaticMethodID(theBridge, name, signature) : nullptr;
	if (id == nullptr)
	{
		failed(e);
		__android_log_print(ANDROID_LOG_ERROR, "CommandersShell", "JNI: no method ShellBridge.%s%s", name, signature);
	}
	return id;
}

jstring toJava(JNIEnv* e, const std::string& text)
{
	// Modified UTF-8 differs from UTF-8 only for NUL and the characters outside the BMP, which the shell never sends.
	return e->NewStringUTF(text.c_str());
}

std::string fromJava(JNIEnv* e, jstring text)
{
	if (text == nullptr)
		return std::string();
	const char* chars = e->GetStringUTFChars(text, nullptr);
	std::string out = chars != nullptr ? chars : "";
	if (chars != nullptr)
		e->ReleaseStringUTFChars(text, chars);
	return out;
}

jobjectArray toJava(JNIEnv* e, const std::vector<std::string>& texts)
{
	jclass string = e->FindClass("java/lang/String");
	jobjectArray array = e->NewObjectArray(static_cast<jsize>(texts.size()), string, nullptr);
	for (size_t i = 0; i < texts.size(); ++i)
	{
		jstring item = toJava(e, texts[i]);
		e->SetObjectArrayElement(array, static_cast<jsize>(i), item);
		e->DeleteLocalRef(item);
	}
	e->DeleteLocalRef(string);
	return array;
}

bool failed(JNIEnv* e)
{
	if (e == nullptr || !e->ExceptionCheck())
		return false;
	e->ExceptionDescribe();
	e->ExceptionClear();
	return true;
}
} // namespace android_shell

using namespace android_shell;

extern "C" JNIEXPORT jint JNI_OnLoad(JavaVM* vm, void*)
{
	theVm = vm;
	JNIEnv* e = nullptr;
	if (vm->GetEnv(reinterpret_cast<void**>(&e), JNI_VERSION_1_6) != JNI_OK)
		return JNI_ERR;
	jclass found = e->FindClass("net/commandersonline/app/ShellBridge");
	if (found == nullptr)
		return JNI_ERR;
	theBridge = static_cast<jclass>(e->NewGlobalRef(found));
	e->DeleteLocalRef(found);
	return JNI_VERSION_1_6;
}

// ---- webview::webview ----

namespace webview
{
struct webview::Impl
{
	std::mutex lock;
	std::vector<std::string> scripts;
	std::map<std::string, Binding> bindings;
	std::deque<std::function<void()>> queue;
};

namespace
{
webview* theView = nullptr;

void callStatic(const char* name, const char* signature, const std::string& a)
{
	JNIEnv* e = env();
	jmethodID id = method(name, signature);
	if (e == nullptr || id == nullptr)
		return;
	jstring text = toJava(e, a);
	e->CallStaticVoidMethod(bridgeClass(), id, text);
	e->DeleteLocalRef(text);
	failed(e);
}
} // namespace

webview::webview(bool, void*) : m_impl(new Impl)
{
	theView = this;
}

webview::~webview()
{
	if (theView == this)
		theView = nullptr;
	delete m_impl;
}

void webview::navigate(const std::string& url)
{
	callStatic("navigate", "(Ljava/lang/String;)V", url);
}

void webview::set_html(const std::string& html)
{
	callStatic("setHtml", "(Ljava/lang/String;)V", html);
}

void webview::init(const std::string& js)
{
	std::lock_guard<std::mutex> lock(m_impl->lock);
	m_impl->scripts.push_back(js);
}

void webview::eval(const std::string& js)
{
	callStatic("evaluate", "(Ljava/lang/String;)V", js);
}

void webview::bind(const std::string& name, Binding fn, void* arg)
{
	std::lock_guard<std::mutex> lock(m_impl->lock);
	m_impl->bindings[name] = [fn, arg](const std::string& id, const std::string& request, void*) { fn(id, request, arg); };
}

void webview::resolve(const std::string& id, int status, const std::string& result)
{
	JNIEnv* e = env();
	jmethodID resolveId = method("resolve", "(Ljava/lang/String;ILjava/lang/String;)V");
	if (e == nullptr || resolveId == nullptr)
		return;
	jstring idText = toJava(e, id);
	jstring resultText = toJava(e, result);
	e->CallStaticVoidMethod(bridgeClass(), resolveId, idText, static_cast<jint>(status), resultText);
	e->DeleteLocalRef(idText);
	e->DeleteLocalRef(resultText);
	failed(e);
}

void webview::dispatch(std::function<void()> work)
{
	{
		std::lock_guard<std::mutex> lock(m_impl->lock);
		m_impl->queue.push_back(std::move(work));
	}
	JNIEnv* e = env();
	jmethodID post = method("post", "()V");
	if (e != nullptr && post != nullptr)
	{
		e->CallStaticVoidMethod(bridgeClass(), post);
		failed(e);
	}
}

void webview::terminate()
{
	JNIEnv* e = env();
	jmethodID finish = method("finish", "()V");
	if (e != nullptr && finish != nullptr)
	{
		e->CallStaticVoidMethod(bridgeClass(), finish);
		failed(e);
	}
}

std::string webview::bridgeScript() const
{
	// window.<name>(...args) for each bound function, as webview's bind makes it: a promise of the call, sent over the port
	// that the app posts to this frame only (ShellBridge.ready); the calls before the port wait for it.
	std::string glue = R"JS((() => {
  if (window.top !== window || window.__commandersPort) return;
  const pending = new Map();
  const waiting = [];
  let port = null;
  let next = 1;
  window.__commandersPort = true;
  const send = (text) => { if (port) port.postMessage(text); else waiting.push(text); };
  const take = (event) => {
    let answer;
    try { answer = JSON.parse(event.data); } catch (e) { return; }
    const call = pending.get(answer.id);
    if (!call) return;
    pending.delete(answer.id);
    let result;
    try { result = answer.result === '' ? undefined : JSON.parse(answer.result); } catch (e) { result = answer.result; }
    if (answer.status === 0) call.resolve(result); else call.reject(result);
  };
  window.addEventListener('message', (event) => {
    if (event.data !== 'commanders-port' || !event.ports || !event.ports[0] || event.source !== null && event.source !== window) return;
    port = event.ports[0];
    port.onmessage = take;
    while (waiting.length) port.postMessage(waiting.shift());
  });
  const bind = (name) => {
    window[name] = (...params) => new Promise((resolve, reject) => {
      const id = String(next++);
      pending.set(id, { resolve, reject });
      send(JSON.stringify({ id, name, params }));
    });
  };
)JS";
	std::lock_guard<std::mutex> lock(m_impl->lock);
	for (const auto& binding : m_impl->bindings)
		glue += "  bind(" + std::string("'") + binding.first + "');\n";
	glue += "  if (window.CommandersAndroid) window.CommandersAndroid.ready();\n})();\n";
	for (const std::string& script : m_impl->scripts)
		glue += script + "\n";
	return glue;
}

void webview::call(const std::string& id, const std::string& name, const std::string& request)
{
	Binding fn;
	{
		std::lock_guard<std::mutex> lock(m_impl->lock);
		const auto found = m_impl->bindings.find(name);
		if (found == m_impl->bindings.end())
			return;
		fn = found->second;
	}
	fn(id, request, nullptr);
}

void webview::runDispatched()
{
	for (;;)
	{
		std::function<void()> work;
		{
			std::lock_guard<std::mutex> lock(m_impl->lock);
			if (m_impl->queue.empty())
				return;
			work = std::move(m_impl->queue.front());
			m_impl->queue.pop_front();
		}
		work();
	}
}
} // namespace webview

// ---- ShellBridge's natives ----

namespace
{
webview::webview* theAppView = nullptr;
}

extern "C" JNIEXPORT void JNICALL Java_net_commandersonline_app_ShellBridge_nativeStart(JNIEnv* e, jclass, jstring url, jstring game,
	jstring userData, jint width, jint height, jboolean debug)
{
	if (theAppView == nullptr)
		theAppView = new webview::webview(debug != JNI_FALSE, nullptr);
	startAndroidShell(*theAppView, fromJava(e, url), shell::widen(fromJava(e, game)), shell::widen(fromJava(e, userData)), width, height,
		debug != JNI_FALSE);
}

extern "C" JNIEXPORT jstring JNICALL Java_net_commandersonline_app_ShellBridge_nativeBridgeScript(JNIEnv* e, jclass)
{
	return toJava(e, theAppView != nullptr ? theAppView->bridgeScript() : std::string());
}

extern "C" JNIEXPORT void JNICALL Java_net_commandersonline_app_ShellBridge_nativeCall(JNIEnv* e, jclass, jstring id, jstring name,
	jstring request)
{
	if (theAppView != nullptr)
		theAppView->call(fromJava(e, id), fromJava(e, name), fromJava(e, request));
}

extern "C" JNIEXPORT void JNICALL Java_net_commandersonline_app_ShellBridge_nativeRunDispatched(JNIEnv*, jclass)
{
	if (theAppView != nullptr)
		theAppView->runDispatched();
}

/// The player's zip of the game as the game folder (GameZip.java): "" or why it is no game; a descriptor below 0 forgets it.
extern "C" JNIEXPORT jstring JNICALL Java_net_commandersonline_app_ShellBridge_nativeSetGameZip(JNIEnv* e, jclass, jint fd, jstring folder)
{
	if (fd < 0)
	{
		game_zip::close();
		return toJava(e, std::string());
	}
	return toJava(e, game_zip::open(fd, fromJava(e, folder)));
}

/// Where a file of the game folder lies in the zip: { offset, size }, or null when the zip has no such file of the game.
extern "C" JNIEXPORT jlongArray JNICALL Java_net_commandersonline_app_ShellBridge_nativeGameZipEntry(JNIEnv* e, jclass, jstring path)
{
	game_zip::Entry entry;
	if (!game_zip::active() || !game_zip::find(fromJava(e, path).c_str(), entry))
		return nullptr;
	jlongArray result = e->NewLongArray(2);
	const jlong values[2] = { static_cast<jlong>(entry.offset), static_cast<jlong>(entry.size) };
	e->SetLongArrayRegion(result, 0, 2, values);
	return result;
}

/// A line of the Java side for the shell's log (the device, at the start).
extern "C" JNIEXPORT void JNICALL Java_net_commandersonline_app_ShellBridge_nativeLog(JNIEnv* e, jclass, jstring line)
{
	shell::logLine("%s", fromJava(e, line).c_str());
}

/// The player's zip of the game is the game folder now (GameZip.java), from the thread that read it: the shell takes it on
/// its own thread.
extern "C" JNIEXPORT void JNICALL Java_net_commandersonline_app_ShellBridge_nativeGameImported(JNIEnv*, jclass)
{
	if (theAppView != nullptr)
		theAppView->dispatch([] { androidGameImported(); });
}

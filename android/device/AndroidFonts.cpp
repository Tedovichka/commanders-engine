// The Android app: the fonts of the game's GDI (web/compat/gdi_web.cpp) drawn by android.graphics through JNI
// (EngineFonts.java), as the page draws them with a 2D canvas (web_library.js): a system font for the game's face, the
// glyphs drawn one at a time, their coverage into the engine's bitmap.
#include "AndroidJni.h"

#include <cstdint>
#include <cstring>
#include <vector>

namespace
{
struct Methods
{
	jclass fonts = nullptr;
	jmethodID create = nullptr;
	jmethodID metrics = nullptr;
	jmethodID width = nullptr;
	jmethodID draw = nullptr;
};

Methods* methods(JNIEnv* env)
{
	static Methods found;
	if (found.fonts == nullptr)
	{
		found.fonts = AndroidJni_appClass("EngineFonts");
		if (found.fonts == nullptr)
			return nullptr;
		found.create = env->GetStaticMethodID(found.fonts, "create", "(Ljava/lang/String;IIZ)I");
		found.metrics = env->GetStaticMethodID(found.fonts, "metrics", "(I)[I");
		found.width = env->GetStaticMethodID(found.fonts, "textWidth", "(II)I");
		found.draw = env->GetStaticMethodID(found.fonts, "drawChar", "(IIIIII)[B");
	}
	return found.create != nullptr ? &found : nullptr;
}

void clearException(JNIEnv* env)
{
	if (env->ExceptionCheck())
	{
		env->ExceptionDescribe();
		env->ExceptionClear();
	}
}
} // namespace

extern "C" {

int web_gdi_font_create(const char* face, int height, int width, int bold)
{
	JNIEnv* env = AndroidJni_env();
	Methods* m = env != nullptr ? methods(env) : nullptr;
	if (m == nullptr)
		return -1;
	jstring name = env->NewStringUTF(face != nullptr ? face : "Arial");
	const jint font = env->CallStaticIntMethod(m->fonts, m->create, name, height, width, bold != 0 ? JNI_TRUE : JNI_FALSE);
	env->DeleteLocalRef(name);
	clearException(env);
	return font;
}

void web_gdi_font_destroy(int)
{
}

void web_gdi_font_metrics(int font, int* height, int* ascent, int* descent, int* averageWidth, int* maxWidth)
{
	*height = *ascent = *descent = *averageWidth = *maxWidth = 0;
	JNIEnv* env = AndroidJni_env();
	Methods* m = env != nullptr ? methods(env) : nullptr;
	if (m == nullptr || font < 0)
		return;
	jintArray values = static_cast<jintArray>(env->CallStaticObjectMethod(m->fonts, m->metrics, font));
	clearException(env);
	if (values == nullptr)
		return;
	jint v[5] = {};
	env->GetIntArrayRegion(values, 0, 5, v);
	env->DeleteLocalRef(values);
	*height = v[0];
	*ascent = v[1];
	*descent = v[2];
	*averageWidth = v[3];
	*maxWidth = v[4];
}

int web_gdi_text_width(int font, int character)
{
	JNIEnv* env = AndroidJni_env();
	Methods* m = env != nullptr ? methods(env) : nullptr;
	if (m == nullptr || font < 0)
		return 0;
	const jint width = env->CallStaticIntMethod(m->fonts, m->width, font, character);
	clearException(env);
	return width;
}

/// The character at x, y (the top of its cell) on a bitmap cleared to black, as 24-bit grey rows of the stride.
void web_gdi_draw_char(int font, int character, int x, int y, unsigned char* bits, int width, int height, int stride)
{
	for (int row = 0; row < height; ++row)
		memset(bits + row * stride, 0, static_cast<size_t>(width) * 3);
	JNIEnv* env = AndroidJni_env();
	Methods* m = env != nullptr ? methods(env) : nullptr;
	if (m == nullptr || font < 0 || width <= 0 || height <= 0)
		return;
	jbyteArray coverage = static_cast<jbyteArray>(env->CallStaticObjectMethod(m->fonts, m->draw, font, character, x, y, width, height));
	clearException(env);
	if (coverage == nullptr)
		return;
	std::vector<uint8_t> alpha(static_cast<size_t>(width) * height);
	env->GetByteArrayRegion(coverage, 0, static_cast<jsize>(alpha.size()), reinterpret_cast<jbyte*>(alpha.data()));
	env->DeleteLocalRef(coverage);
	for (int row = 0; row < height; ++row)
	{
		unsigned char* out = bits + row * stride;
		const uint8_t* in = alpha.data() + static_cast<size_t>(row) * width;
		for (int col = 0; col < width; ++col)
		{
			*out++ = in[col];
			*out++ = in[col];
			*out++ = in[col];
		}
	}
}

} // extern "C"

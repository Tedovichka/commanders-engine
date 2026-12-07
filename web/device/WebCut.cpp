// What the browser port cuts out of the engine, as the code that calls it allows: the sounds that the
// animations of WW3D2 trigger through WWAudio, which Zero Hour does not use (its sounds go through
// GameAudio), the input methods of Windows and the web browser of the shell.
#include "PreRTS.h"

#include "GameClient/IMEManager.h"
#include "WW3D2/animatedsoundmgr.h"

void AnimatedSoundMgrClass::Initialize(const char*) {}
void AnimatedSoundMgrClass::Shutdown() {}
const char* AnimatedSoundMgrClass::Get_Embedded_Sound_Name(HAnimClass*) { return nullptr; }
float AnimatedSoundMgrClass::Trigger_Sound(HAnimClass*, float, float new_frame, const Matrix3D&) { return new_frame; }

IMEManagerInterface* TheIMEManager = nullptr;
IMEManagerInterface* CreateIMEManagerInterface() { return nullptr; }

// The pages of the web that the INI files name for the browser of the shell, which is cut: their blocks
// are read up to their End.
void INI::parseWebpageURLDefinition(INI* ini)
{
	for (;;)
	{
		ini->readLine();
		const char* field = strtok(ini->m_buffer, INI::getSeps());
		if (ini->isEOF() || (field != nullptr && stricmp(field, ini->getEndToken()) == 0))
			return;
	}
}

// The web browser of the shell: none.
#include "GameNetwork/WOLBrowser/WebBrowser.h"

WebBrowser* TheWebBrowser = nullptr;

// The screenshots of W3DScreenshot.cpp, which a thread of their own compresses.
#include "W3DDevice/GameClient/W3DScreenshot.h"

void W3D_TakeCompressedScreenshot(ScreenshotFormat, Int) {}
void W3D_UpdateScreenshotMessages() {}

// The message boxes of the system, which go to the log of the page, and the state of the screen saver.
#include "Common/OSDisplay.h"

OSDisplayButtonType OSDisplayWarningBox(AsciiString p, AsciiString m, UnsignedInt, UnsignedInt)
{
	printf("Warning: %s: %s\n", p.str(), m.str());
	return OSDBT_OK;
}

void OSDisplaySetBusyState(Bool, Bool) {}

// The embedded browser of WW3D2, which Zero Hour does not embed.
#include "WW3D2/dx8webbrowser.h"

bool DX8WebBrowser::Initialize(const char*, const char*, const char*, const char*) { return false; }
void DX8WebBrowser::Shutdown() {}
void DX8WebBrowser::Update() {}
void DX8WebBrowser::Render(int) {}

// The registry of WWLib (registry.cpp, which its list builds for Windows only), where the device and the
// display keep their settings of Windows: the browser port keeps none, every value is the default.
#include "WWLib/registry.h"

bool RegistryClass::IsLocked = false;
bool RegistryClass::Exists(const char*) { return false; }
RegistryClass::RegistryClass(const char*, bool) : Key(0), IsValid(false) {}
RegistryClass::~RegistryClass() {}
int RegistryClass::Get_Int(const char*, int def_value) { return def_value; }
void RegistryClass::Set_Int(const char*, int) {}
bool RegistryClass::Get_Bool(const char*, bool def_value) { return def_value; }
void RegistryClass::Set_Bool(const char*, bool) {}
float RegistryClass::Get_Float(const char*, float def_value) { return def_value; }
void RegistryClass::Set_Float(const char*, float) {}
char* RegistryClass::Get_String(const char*, char* value, int value_size, const char* default_string)
{
	if (value != nullptr && value_size > 0)
		snprintf(value, value_size, "%s", default_string != nullptr ? default_string : "");
	return value;
}
void RegistryClass::Get_String(const char*, StringClass& string, const char* default_string) { string = default_string != nullptr ? default_string : ""; }
void RegistryClass::Set_String(const char*, const char*) {}
void RegistryClass::Get_String(const WCHAR*, WideStringClass& string, const WCHAR* default_string) { string = default_string != nullptr ? default_string : L""; }
void RegistryClass::Set_String(const WCHAR*, const WCHAR*) {}
void RegistryClass::Get_Bin(const char*, void*, int) {}
int RegistryClass::Get_Bin_Size(const char*) { return 0; }
void RegistryClass::Set_Bin(const char*, const void*, int) {}
void RegistryClass::Get_Value_List(DynamicVectorClass<StringClass>&) {}
void RegistryClass::Delete_Value(const char*) {}
void RegistryClass::Deleta_All_Values() {}

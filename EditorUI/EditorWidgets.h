#pragma once

#include <string>

#include "../imgui/imgui.h"

struct AudioRef;

int IGStdStringInputCallback(ImGuiInputTextCallbackData* data);
bool IGStdStringInput(const char* label, std::string& str);
void IGAudioRef(const char* name, AudioRef& ref);
void IGMessageValue(const char* name, uint32_t& ref);

#include "EditorWidgets.h"

#include "../AudioManager.h"
#include "../gameobj.h"

int IGStdStringInputCallback(ImGuiInputTextCallbackData* data) {
	if (data->EventFlag == ImGuiInputTextFlags_CallbackResize) {
		std::string* str = (std::string*)data->UserData;
		str->resize(data->BufTextLen);
		data->Buf = (char*)str->data();
	}
	return 0;
}
bool IGStdStringInput(const char* label, std::string& str) {
	return ImGui::InputText(label, str.data(), str.capacity() + 1, ImGuiInputTextFlags_CallbackResize, IGStdStringInputCallback, &str);
}

void IGAudioRef(const char* name, AudioRef& ref)
{
	AudioObject* obj = g_scene.audioMgr.getObject(ref.id);
	std::string preview = std::to_string(ref.id);
	if (obj) {
		preview += ": ";
		preview += g_scene.audioMgr.audioNames[ref.id];
	}
	if (ImGui::BeginCombo(name, preview.c_str())) {
		if (ImGui::Selectable("/", ref.id == 0))
			ref.id = 0;
		for (size_t i = 0; i < g_scene.audioMgr.audioObjects.size(); ++i) {
			auto& objptr = g_scene.audioMgr.audioObjects[i];
			if (objptr) {
				auto& name = g_scene.audioMgr.audioNames[i];
				ImGui::PushID(i);
				if (ImGui::Selectable("##Sound", ref.id == (uint32_t)i)) {
					ref.id = (uint32_t)i;
				}
				ImGui::SameLine();
				ImGui::Text("%zu: %s", i, name.c_str());
				ImGui::PopID();
			}
		}
		ImGui::EndCombo();
	}
	if (ImGui::BeginDragDropSource()) {
		ImGui::SetDragDropPayload("AudioRef", &ref.id, 4);
		ImGui::TextUnformatted(preview.c_str());
		ImGui::EndDragDropSource();
	}
	if (ImGui::BeginDragDropTarget()) {
		if (const ImGuiPayload* pay = ImGui::AcceptDragDropPayload("AudioRef")) {
			uint32_t pid = *(uint32_t*)pay->Data;
			ref.id = pid;
		}
		ImGui::EndDragDropTarget();
	}
}

void IGMessageValue(const char* name, uint32_t& ref)
{
	auto getName = [](int id) -> std::string {
		auto it = g_scene.msgDefinitions.find(id);
		if (it != g_scene.msgDefinitions.end()) {
			return std::to_string(id) + ": " + it->second.first;
		}
		return "(empty)";
		};

	if (ImGui::BeginCombo(name, getName(ref).c_str())) {
		if (ImGui::Selectable("(empty)", ref == 0))
			ref = 0;
		for (auto& [id, msg] : g_scene.msgDefinitions) {
			if (ImGui::Selectable(getName(id).c_str(), ref == id))
				ref = id;
			if (ImGui::IsItemHovered())
				ImGui::SetTooltip("%s", msg.second.c_str());
		}
		ImGui::EndCombo();
	}
}

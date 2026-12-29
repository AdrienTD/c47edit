#include "DBLListEditor.h"

#include "EditorState.h"
#include "EditorWidgets.h"
#include "../GuiUtils.h"
#include "../ScriptParser.h"
#include "../video.h"

#include <optional>

#include "../imgui/imgui.h"
#include <stb_image.h>
#include <stb_image_write.h>

// ---- Includes to be removed:
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <GL/gl.h>
#include <GL/glu.h>

// ----

static constexpr uint32_t swap_rb(uint32_t a) { return (a & 0xFF00FF00) | ((a & 0xFF0000) >> 16) | ((a & 255) << 16); }

static std::vector<uint32_t> UnsplitDblImage(GameObject* obj, void* data, int type, int width, int height, bool opacity)
{
	std::vector<uint32_t> unpacked(width * height, 0xFFFF00FF);
	uint8_t* ptr = (uint8_t*)data;
	auto read8 = [&ptr]() {uint8_t val = *(uint8_t*)ptr; ptr += 1; return val; };
	auto read16 = [&ptr]() {int16_t val = *(int16_t*)ptr; ptr += 2; return val; };
	auto read32 = [&ptr]() {int32_t val = *(int32_t*)ptr; ptr += 4; return val; };
	bool weird = false;
	int numQuads = read32();
	if (numQuads == 0x40000001) {
		numQuads = read32();
		weird = true;
	}
	numQuads &= 0xFFFFFF;
	int numVerts = read32();
	std::vector<std::array<int32_t, 4>> quadIndices;
	std::vector<std::array<int16_t, 2>> vertices;
	quadIndices.resize(numQuads);
	for (auto& qi : quadIndices)
		for (auto& c : qi)
			c = read32();
	vertices.resize(numVerts);
	for (auto& v : vertices)
		for (auto& c : v)
			c = read32();
	std::vector<uint32_t> palette;
	if (type >= 2 && type <= 4) {
		int numPaletteColors = read32();
		palette.resize(numPaletteColors);
		for (uint32_t& c : palette)
			c = swap_rb(read32());
	}
	for (int i = 0; i < numQuads; ++i) {
		auto& qi = quadIndices[i];
		auto [lowX, highX] = std::minmax({ vertices[qi[0]][0], vertices[qi[1]][0], vertices[qi[2]][0], vertices[qi[3]][0] });
		auto [lowY, highY] = std::minmax({ vertices[qi[0]][1], vertices[qi[1]][1], vertices[qi[2]][1], vertices[qi[3]][1] });
		if (weird)
			read32();
		int16_t dw = read16();
		int16_t dh = read16();
		int16_t s2 = read16();
		int16_t s3 = read16();
		int rw = (s2 >= 0) ? s2 : dw;
		int rh = (s3 >= 0) ? s3 : dh;
		if (type == 0) {
			for (int dy = 0; dy < dh; ++dy) {
				for (int dx = 0; dx < dw; ++dx) {
					uint32_t c = swap_rb(read32());
					if (dx < rw && dy < rh)
						unpacked[(lowY + dy) * width + (lowX + dx)] = c;
				}
			}
		}
		else if (type == 2) {
			for (int dy = 0; dy < dh; ++dy) {
				for (int dx = 0; dx < dw; ++dx) {
					uint32_t c = palette[read8()];
					if (dx < rw && dy < rh)
						unpacked[(lowY + dy) * width + (lowX + dx)] = c;
				}
			}
		}
		else if (type == 3) {
			for (int dy = 0; dy < dh; ++dy) {
				for (int dx = 0; dx < dw; ++dx) {
					uint32_t c = palette[read8()] & 0xFFFFFF;
					if (dx < rw && dy < rh)
						unpacked[(lowY + dy) * width + (lowX + dx)] = c;
				}
			}
			for (int dy = 0; dy < dh; ++dy) {
				for (int dx = 0; dx < dw; ++dx) {
					uint8_t val = read8();
					if (dx < rw && dy < rh)
						unpacked[(lowY + dy) * width + (lowX + dx)] |= (uint32_t)val << 24;
				}
			}
		}
		else if (type == 4) {
			for (int dy = 0; dy < dh; ++dy) {
				for (int dx = 0; dx < dw; dx += 2) {
					uint8_t byte = read8();
					if (dx < rw && dy < rh)
						unpacked[(lowY + dy) * width + (lowX + dx)] = palette[byte & 15];
					if (dx + 1 < rw && dy < rh)
						unpacked[(lowY + dy) * width + (lowX + dx + 1)] = palette[byte >> 4];
				}
			}
		}

	}
	if (opacity) {
		// inverse alpha
		for (auto& col : unpacked)
			col ^= 0xFF000000;
	}
	else {
		// force alpha to 255
		for (auto& col : unpacked)
			col = 0xFF000000 | (col & 0x00FFFFFF);
	}
	return unpacked;
}

static std::vector<uint8_t> SplitDblImage(uint32_t* image, int width, int height) {
	// NOTE: Texture pieces can only have a max size of 256x256 pixels.
	// For D3D and OGL renderers, pieces can be non power of 2.
	// For Glide, they HAVE to be power of 2.
	// Hence:
	// This algorithm will split image in 256x256 textures, remaining are upped to power of 2.
	// Not exactly how the original dbl images were splitted by devs, but good enough.

	std::vector<uint8_t> buffer;
	auto writeAny = [&buffer](const auto& val) {uint8_t* ptr = (uint8_t*)&val; buffer.insert(buffer.end(), ptr, ptr + sizeof(val)); };
	auto write16 = [&](int16_t val) {writeAny(val); };
	auto write32 = [&](int32_t val) {writeAny(val); };
	auto bitceil = [](uint32_t val) {
		for (uint32_t t = 0x80000000; t != 0; t >>= 1) {
			if (t & val) {
				return (t == val) ? t : (t << 1);
			}
		}
		return 0u;
		};

	static constexpr int MAX_LENGTH = 256;
	int numQuadsX = width / MAX_LENGTH + ((width % MAX_LENGTH) ? 1 : 0);
	int numQuadsY = height / MAX_LENGTH + ((height % MAX_LENGTH) ? 1 : 0);
	int numQuads = numQuadsX * numQuadsY;
	int numVertices = (numQuadsX + 1) * (numQuadsY + 1);
	write32(numQuads);
	write32(numVertices);
	for (int y = 0; y < numQuadsY; ++y) {
		for (int x = 0; x < numQuadsX; ++x) {
			write32((y + 1) * (numQuadsX + 1) + x);
			write32((y + 1) * (numQuadsX + 1) + x + 1);
			write32(y * (numQuadsX + 1) + x + 1);
			write32(y * (numQuadsX + 1) + x);
		}
	}
	for (int y = 0; y < numQuadsY + 1; ++y) {
		for (int x = 0; x < numQuadsX + 1; ++x) {
			write32(std::min(x * MAX_LENGTH, width));
			write32(std::min(y * MAX_LENGTH, height));
		}
	}
	for (int y = 0; y < numQuadsY; ++y) {
		for (int x = 0; x < numQuadsX; ++x) {
			int px0 = x * MAX_LENGTH;
			int py0 = y * MAX_LENGTH;
			int px1 = std::min((x + 1) * MAX_LENGTH, width);
			int py1 = std::min((y + 1) * MAX_LENGTH, height);
			int sqwidth = px1 - px0;
			int sqheight = py1 - py0;
			int texwidth = bitceil(sqwidth);
			int texheight = bitceil(sqheight);
			write16(texwidth);
			write16(texheight);
			write16(sqwidth);
			write16(sqheight);
			for (int v = py0; v < py0 + texheight; ++v) {
				for (int u = px0; u < px0 + texwidth; ++u) {
					if (u < px1 && v < py1)
						write32(swap_rb(image[v * width + u]) ^ 0xFF000000);
					else
						write32(0);
				}
			}
		}
	}
	return buffer;
}

static GLuint GetDblImageTexture(GameObject* obj, void* data, int type, int width, int height, bool opacity, bool refresh) {
	static GameObject* previousObj = nullptr;
	static GLuint tex = 0;
	if (!refresh && obj == previousObj)
		return tex;
	if (tex)
		glDeleteTextures(1, &tex);
	previousObj = obj;

	auto image = UnsplitDblImage(obj, data, type, width, height, opacity);
	glGenTextures(1, &tex);
	glBindTexture(GL_TEXTURE_2D, tex);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
	glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
	glTexImage2D(GL_TEXTURE_2D, 0, 4, width, height, 0, GL_RGBA, GL_UNSIGNED_BYTE, image.data());
	return tex;
}


void IGDBLList(EditorState& editor, DBLList& dbl, const std::vector<ClassInfo::ObjectMember>& members, const std::vector<ClassInfo::ObjectComponent>* components)
{
	size_t memberIndex = 0;
	std::optional<int> nextComponentIndex = (components && !components->empty()) ? std::make_optional(0) : std::nullopt;

	const bool memberListMatching = members.size() == dbl.entries.size();
	if (!memberListMatching) {
		ImGui::TextColored(ImVec4(1.0f, 1.0f, 0.0f, 1.0f), "The properties do not match with the class and routines!");
	}

	ImGui::InputScalar("DBL Flags", ImGuiDataType_U32, &dbl.flags);
	for (auto e = dbl.entries.begin(); e != dbl.entries.end(); e++)
	{
		static const ClassInfo::ClassMember oobClassMember = { "", "OOB" };
		static const ClassInfo::ObjectMember oobObjMember = { &oobClassMember };
		const auto& [mem, arrayIndex] = (memberIndex < members.size()) ? members[memberIndex] : oobObjMember;
		std::string nameIndexed;
		if (arrayIndex != -1)
			nameIndexed = mem->name + '[' + std::to_string(arrayIndex) + ']';
		const std::string& name = (arrayIndex != -1) ? nameIndexed : mem->name;
		ImGui::PushID(memberIndex);

		// component / routine header
		if (nextComponentIndex && memberIndex == components->at(*nextComponentIndex).startIndex) {
			const auto& component = components->at(*nextComponentIndex);
			int componentIndex = *nextComponentIndex;
			ImGui::SeparatorText(component.name.c_str());
			ImGui::SameLine(ImGui::GetContentRegionMax().x - 56.0f);
			nextComponentIndex = (componentIndex + 1 == components->size()) ? std::nullopt : std::make_optional(componentIndex + 1);
			int newCpntNumber = components->at(componentIndex).number;
			ImGui::SetNextItemWidth(28.0f);
			if (ImGui::InputInt("##CpntNum", &newCpntNumber, 0)) {
				std::string updatedRouteString;
				bool firstTime = true;
				for (int cpnt = 0; cpnt < components->size(); ++cpnt) {
					if (!firstTime)
						updatedRouteString.push_back(',');
					firstTime = false;
					updatedRouteString += components->at(cpnt).name;
					updatedRouteString += ' ';
					updatedRouteString += std::to_string((cpnt == componentIndex) ? newCpntNumber : components->at(cpnt).number);
				}
				std::string& routstr = std::get<std::string>(dbl.entries[0].value);
				routstr = std::move(updatedRouteString);
			}
			ImGui::SameLine(0.0);
			ImGui::BeginDisabled(!memberListMatching);
			if (ImGui::Button("X")) {
				const int startIndex = component.startIndex;
				const int numElements = component.numElements;
				std::string updatedRouteString;
				bool firstTime = true;
				for (int cpnt = 0; cpnt < components->size(); ++cpnt) {
					if (cpnt == componentIndex)
						continue;
					if (!firstTime)
						updatedRouteString.push_back(',');
					firstTime = false;
					updatedRouteString += components->at(cpnt).name;
					updatedRouteString += ' ';
					updatedRouteString += std::to_string(components->at(cpnt).number);
				}
				std::string& routstr = std::get<std::string>(dbl.entries[0].value);
				routstr = std::move(updatedRouteString);
				editor.deferredCommand = [&dbl, startIndex, numElements]()
					{
						auto it = dbl.entries.begin() + startIndex;
						dbl.entries.erase(it, it + numElements);
					};
			}
			if (ImGui::IsItemHovered()) {
				ImGui::SetTooltip("Remove routine");
			}
			ImGui::EndDisabled();
		}

		if (mem->isProtected)
			ImGui::BeginDisabled();
		ImGui::Text("%1X", e->flags >> 4);
		ImGui::SameLine();
		using ET = DBLEntry::EType;
		switch (e->type)
		{
		case ET::UNDEFINED:
			ImGui::Text("0"); break;
		case ET::DOUBLE:
			ImGui::InputDouble(name.c_str(), &std::get<double>(e->value)); break;
		case ET::FLOAT:
			ImGui::InputFloat(name.c_str(), &std::get<float>(e->value)); break;
		case ET::INT:
		{
			uint32_t& ref = std::get<uint32_t>(e->value);
			if (mem->type == "BOOL") {
				bool val = ref;
				if (ImGui::Checkbox(name.c_str(), &val))
					ref = val ? 1 : 0;
			}
			else if (mem->type == "ENUM") {
				if (ImGui::BeginCombo(name.c_str(), mem->valueChoices[ref].c_str())) {
					for (size_t i = 0; i < mem->valueChoices.size(); ++i)
						if (ImGui::Selectable(mem->valueChoices[i].c_str(), ref == (uint32_t)i))
							ref = (uint32_t)i;
					ImGui::EndCombo();
				}
			}
			else {
				ImGui::InputInt(name.c_str(), (int*)&ref);
			}
			break;
		}
		case ET::STRING:
		case ET::FILE:
		{
			auto& str = std::get<std::string>(e->value);
			//IGStdStringInput((e->type == 5) ? "Filename" : "String", str);
			IGStdStringInput(name.c_str(), str);
			break;
		}
		case ET::TERMINATOR:
			ImGui::Separator(); break;
		case ET::DATA: {
			auto& data = std::get<std::vector<uint8_t>>(e->value);
			ImGui::Text("Data (%s): %zu bytes", name.c_str(), data.size());
			ImGui::SameLine();
			if (ImGui::SmallButton("Export")) {
				FILE* file;
				fopen_s(&file, "c47data.bin", "wb");
				fwrite(data.data(), data.size(), 1, file);
				fclose(file);
			}
			ImGui::SameLine();
			if (ImGui::SmallButton("Import")) {
				FILE* file;
				fopen_s(&file, "c47data.bin", "rb");
				fseek(file, 0, SEEK_END);
				auto len = ftell(file);
				fseek(file, 0, SEEK_SET);
				data.resize(len);
				fread(data.data(), data.size(), 1, file);
				fclose(file);
			}
			if (name == "Squares") {
				std::string& name = std::get<std::string>((e + 1)->value);
				uint32_t& width = std::get<uint32_t>((e + 2)->value);
				uint32_t& height = std::get<uint32_t>((e + 3)->value);
				uint32_t& picSplitX = std::get<uint32_t>((e + 4)->value);
				uint32_t& picSplitY = std::get<uint32_t>((e + 5)->value);
				uint32_t& opacity = std::get<uint32_t>((e + 6)->value);
				uint32_t& format = std::get<uint32_t>((e + 12)->value);
				uint32_t& picSize = std::get<uint32_t>((e + 13)->value);
				bool refresh = false;
				if (ImGui::Button("Import image")) {
					auto fpath = GuiUtils::OpenDialogBox("PNG Image\0*.png\0\0\0\0", "png");
					if (!fpath.empty()) {
						int impWidth, impHeight, impChannels;
						auto image = stbi_load(fpath.u8string().c_str(), &impWidth, &impHeight, &impChannels, 4);
						data = SplitDblImage((uint32_t*)image, impWidth, impHeight);
						width = impWidth;
						height = impHeight;
						picSplitX = 0;
						picSplitY = 0;
						format = 0;
						picSize = 0;
						stbi_image_free(image);
						refresh = true;
					}
				}
				if (!data.empty()) {
					ImGui::SameLine();
					if (ImGui::Button("Export image")) {
						auto fname = std::filesystem::path(name).stem().string() + ".png";
						auto fpath = GuiUtils::SaveDialogBox("PNG Image\0*.png\0\0\0\0", "png", fname.c_str());
						if (!fpath.empty()) {
							auto image = UnsplitDblImage(editor.selobj, data.data(), format, width, height, opacity);
							stbi_write_png(fpath.u8string().c_str(), width, height, 4, image.data(), 0);
						}
					}
					GLuint tex = GetDblImageTexture(editor.selobj, data.data(), format, width, height, opacity, refresh);
					int dispHeight = std::min(128u, height);
					int dispWidth = width * dispHeight / height;
					ImGui::Image((void*)(uintptr_t)tex, ImVec2((float)dispWidth, (float)dispHeight));
				}
			}
			break;
		}
		case ET::ZGEOMREF:
			if (auto& obj = std::get<GORef>(e->value); obj.valid()) {
				ImGui::LabelText(name.c_str(), "Object %s::%s", ClassInfo::GetObjTypeString(obj->type), obj->name.c_str());
				if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left))
					editor.nextobjtosel = obj.get();
			}
			else
				ImGui::LabelText(name.c_str(), "Object <Invalid>");

			if (ImGui::BeginPopupContextItem("ObjRefMenu")) {
				if (ImGui::MenuItem("Clear"))
					e->value = GORef();
				ImGui::EndPopup();
			}
			if (ImGui::BeginDragDropTarget())
			{
				if (const ImGuiPayload* pl = ImGui::AcceptDragDropPayload("GameObject"))
				{
					e->value.emplace<GORef>(*(GameObject**)pl->Data);
				}
				ImGui::EndDragDropTarget();
			}
			break;
		case ET::ZGEOMREFTAB: {
			auto& vec = std::get<std::vector<GORef>>(e->value);
			if (ImGui::BeginListBox("##Objlist", ImVec2(0, 64))) {
				int index = 0;
				int removingIndex = -1;
				for (auto& obj : vec)
				{
					ImGui::PushID(index);
					if (obj.valid())
						ImGui::Text("%s", obj->name.c_str());
					else
						ImGui::TextUnformatted("<Invalid>");
					if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left))
						editor.nextobjtosel = obj.get();
					if (ImGui::BeginPopupContextItem("ObjRefMenu")) {
						if (ImGui::MenuItem("Nullify"))
							obj.deref();
						if (ImGui::MenuItem("Remove"))
							removingIndex = index;
						ImGui::EndPopup();
					}
					if (ImGui::BeginDragDropTarget())
					{
						if (const ImGuiPayload* pl = ImGui::AcceptDragDropPayload("GameObject"))
						{
							obj = *(GameObject**)pl->Data;
						}
						ImGui::EndDragDropTarget();
					}
					ImGui::PopID();
					index += 1;
				}
				ImGui::EndListBox();
				ImGui::SameLine();
				ImGui::BeginGroup();
				ImGui::Text("%s\n\nCount:", name.c_str());
				ImGui::SetNextItemWidth(-1.0f);
				uint32_t listCount = (uint32_t)vec.size();
				if (ImGui::InputScalar("##ListLabel", ImGuiDataType_U32, &listCount, nullptr, nullptr, nullptr, ImGuiInputTextFlags_EnterReturnsTrue))
					vec.resize(listCount);
				ImGui::EndGroup();

				if (removingIndex >= 0) {
					vec.erase(vec.begin() + removingIndex);
				}
			}
			break;
		}
		case ET::MSG:
			IGMessageValue(name.c_str(), std::get<uint32_t>(e->value));
			break;
		case ET::SNDREF: {
			IGAudioRef(name.c_str(), std::get<AudioRef>(e->value));
			break;
		}
		case ET::SCRIPT: {
			DBLList& dbl = std::get<DBLList>(e->value);

			std::vector<ClassInfo::ClassMember> scriptBody;
			static std::vector<ClassInfo::ObjectMember> oScriptBody;
			oScriptBody.clear();
			if (!dbl.entries.empty()) {
				if (ImGui::Button("Update script")) {
					try {
						const auto& scriptFile = std::get<std::string>(dbl.entries.at(0).value);
						const auto& scriptPropertiesString = std::get<std::string>(dbl.entries.at(1).value);

						ScriptParser parser(g_scene);
						parser.parseFile(scriptFile);
						auto newPropertiesString = parser.getNativeImportPropertyList(parser.lastScript);

						auto oldPropertyList = ClassInfo::ProcessClassMemberListString(scriptPropertiesString);
						auto newPropertyList = ClassInfo::ProcessClassMemberListString(newPropertiesString);
						std::vector<ClassInfo::ObjectMember> oldObjectMembers;
						std::vector<ClassInfo::ObjectMember> newObjectMembers;
						ClassInfo::AddDBLMemberInfo(oldObjectMembers, oldPropertyList);
						ClassInfo::AddDBLMemberInfo(newObjectMembers, newPropertyList);

						std::vector<DBLEntry> newDblEntries;
						newDblEntries.reserve(2 + newPropertyList.size());
						DBLEntry newDbl0 = dbl.entries.at(0);
						DBLEntry newDbl1 = dbl.entries.at(1);
						newDbl1.value = newPropertiesString;

						auto memberKey = [](const ClassInfo::ObjectMember& member)
							{
								return std::make_tuple(member.info->name, member.arrayIndex);
							};
						using MemberKeyType = std::invoke_result_t<decltype(memberKey), ClassInfo::ObjectMember>;
						std::map<MemberKeyType, const DBLEntry*> originalDblEntries;
						if (dbl.entries.size() != oldObjectMembers.size() + 2)
							throw "Num of old props does not match count in member list string";
						for (size_t i = 0; i < oldObjectMembers.size(); ++i) {
							originalDblEntries[memberKey(oldObjectMembers[i])] = &dbl.entries[2 + i];
						}

						DBLList temp;
						temp.flags = dbl.flags;
						temp.entries.push_back(newDbl0);
						temp.entries.push_back(newDbl1);
						temp.addMembers(newObjectMembers);
						assert(temp.entries.size() == newObjectMembers.size() + 2);

						for (size_t i = 0; i < newObjectMembers.size(); ++i) {
							auto& newEntry = temp.entries[2 + i];
							auto newKey = memberKey(newObjectMembers[i]);
							if (auto it = originalDblEntries.find(newKey); it != originalDblEntries.end()) {
								// members coexist in old & new member list -> keep old value
								if (newEntry.type == it->second->type)
									newEntry.value = it->second->value;
							}
						}

						dbl = std::move(temp);
					}
					catch (const ScriptParserError& error) {
						GuiUtils::MsgBox_Ok("Script parser error:\n" + error.message, GuiUtils::MsgBoxIcon::Error);
					}
					catch (const char* error) {
						GuiUtils::MsgBox_Ok(std::string("Script parser error:\n") + error, GuiUtils::MsgBoxIcon::Error);
					}
				}

				static const ClassInfo::ClassMember scriptHeader[2] = { {"", "ScriptFile"}, {"", "ScriptMembers", {}, {}, 1, true} };
				oScriptBody = { {&scriptHeader[0]}, {&scriptHeader[1]} };

				const auto& memberListString = std::get<std::string>(dbl.entries.at(1).value);
				scriptBody = ClassInfo::ProcessClassMemberListString(memberListString);
				ClassInfo::AddDBLMemberInfo(oScriptBody, scriptBody);
			}
			else {
				if (ImGui::Button("Add script")) {
					dbl.entries.resize(3);
					dbl.entries[0].type = DBLEntry::EType::STRING;
					dbl.entries[0].value.emplace<std::string>();
					dbl.entries[1].type = DBLEntry::EType::STRING;
					dbl.entries[1].value.emplace<std::string>();
					dbl.entries[2].type = DBLEntry::EType::TERMINATOR;
					dbl.entries[2].value.emplace<std::monostate>();
				}
			}

			ImGui::Indent();
			IGDBLList(editor, dbl, oScriptBody);
			ImGui::Unindent();
			break;
		}
		default:
			ImGui::Text("Unknown type %u", e->type); break;
		}
		if (mem->isProtected)
			ImGui::EndDisabled();
		ImGui::PopID();
		memberIndex += 1;
	}
}


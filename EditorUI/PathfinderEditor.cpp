#include "PathfinderEditor.h"

#include "../gameobj.h"
#include "../PathfinderInfo.h"
#include "EditorWidgets.h"

#include "../imgui/imgui.h"

#include <random>

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <GL/gl.h>
#include <GL/glu.h>

void IGPathfinderInfo(EditorState& editor)
{
	ImGui::Begin("Pathfinder info", &editor.wndShowPathfinderInfo);
	auto walkObj = [&editor](GameObject* obj, const auto& rec) -> void {
		if (obj->type == 111) { // ZPathFinder2
			if (ImGui::Selectable(obj->name.c_str(), editor.pathfinderObject.get() == obj)) {
				editor.pathfinderObject = obj;
				auto& dblEntry = obj->dbl.entries.at(14);
				auto& pfdata = std::get<std::vector<uint8_t>>(dblEntry.value);
				editor.pfInfo = PfInfo::fromBytes(pfdata.data());
			}
		}
		for (GameObject* child : obj->subobj)
			rec(child, rec);
		};
	if (ImGui::BeginCombo("Pathfinder Object", editor.pathfinderObject ? editor.pathfinderObject->name.c_str() : "")) {
		walkObj(g_scene.rootobj, walkObj);
		ImGui::EndCombo();
	}
	ImGui::Checkbox("Render", &editor.renderPfInfo);
	ImGui::Separator();
	if (GameObject* pathfinderObject = editor.pathfinderObject.get()) {
		if (ImGui::Button("Update")) {
			pathfinderObject->dbl.entries.at(14).value = editor.pfInfo.toBytes();
		}
		ImGui::Text("Num rooms: %zu", editor.pfInfo.rooms.size());
		ImGui::Text("Num room instances: %zu", editor.pfInfo.roomInstances.size());
		ImGui::Text("Num door instances: %zu", editor.pfInfo.doorInstances.size());
		ImGui::Text("Last value: %u", editor.pfInfo.lastValue);
		ImGui::Separator();
		for (size_t i = 0; i < editor.pfInfo.roomInstances.size(); ++i) {
			auto& roomInst = editor.pfInfo.roomInstances[i];
			auto& room = editor.pfInfo.rooms.at(roomInst.roomIndex);
			if (ImGui::TreeNode((void*)i, "%s", roomInst.name.c_str())) {
				IGStdStringInput("Name", roomInst.name);
				Vector3 oldCoords = room.minCoords;
				if (ImGui::DragFloat3("minCoords", &room.minCoords.x)) {
					room.maxCoords += room.minCoords - oldCoords;
				}
				ImGui::TreePop();
			}
		}
		if (ImGui::Button("New")) {
			ImGui::OpenPopup("NewPfRoom");
		}
		if (ImGui::BeginPopup("NewPfRoom")) {
			static Vector3 newResolution = Vector3(25.0f, 25.0f, 25.0f);
			static std::array<int, 3> newBlockSize = { 100, 100, 100 };
			ImGui::InputFloat3("Resolution", &newResolution.x);
			ImGui::InputInt3("Blocks", newBlockSize.data());
			if (ImGui::Button("Create")) {
				PfNode node2;
				node2.value = newBlockSize[0];
				node2.comparison = 1;
				node2.leftNodeIndex = 3;
				node2.rightNodeIndex = 0;

				PfNode node3;
				node3.value = newBlockSize[2];
				node3.comparison = 2;
				node3.leftNodeIndex = -2;
				node3.rightNodeIndex = 0;

				PfLeafNode leaf2;
				leaf2.centerX = (float)newBlockSize[0] / 2.0f;
				leaf2.centerZ = (float)newBlockSize[2] / 2.0f;
				leaf2.centerY = 1.0f;

				int roomIndex = (int)editor.pfInfo.rooms.size();

				PfRoom& room = editor.pfInfo.rooms.emplace_back();
				room.leafNodes = { PfLeafNode(), PfLeafNode(), leaf2 };
				room.nodes = { PfNode(), PfNode(), node2, node3 };
				room.layers.resize(newBlockSize[1]);
				room.layers[1].startNodeIndex = 2;
				room.minCoords = Vector3(0.0f, 0.0f, 0.0f);
				room.maxCoords = Vector3(newBlockSize[0], newBlockSize[1], newBlockSize[2]) * newResolution;
				room.resolution = newResolution;
				room.unkString = "huh";

				PfRoomInstance& roomInst = editor.pfInfo.roomInstances.emplace_back();
				roomInst.name = "New room instance";
				roomInst.roomIndex = roomIndex;
			}
			ImGui::EndPopup();
		}
	}
	ImGui::End();
}

void DrawBox(const Vector3& minCoords, const Vector3& maxCoords, bool filled = false)
{
	Vector3 box0(minCoords.x, minCoords.y, minCoords.z);
	Vector3 box1(minCoords.x, minCoords.y, maxCoords.z);
	Vector3 box2(maxCoords.x, minCoords.y, maxCoords.z);
	Vector3 box3(maxCoords.x, minCoords.y, minCoords.z);
	Vector3 box4(minCoords.x, maxCoords.y, minCoords.z);
	Vector3 box5(minCoords.x, maxCoords.y, maxCoords.z);
	Vector3 box6(maxCoords.x, maxCoords.y, maxCoords.z);
	Vector3 box7(maxCoords.x, maxCoords.y, minCoords.z);
	if (filled) {
		glBegin(GL_QUADS);
		glVertex3fv(&box0.x); glVertex3fv(&box1.x); glVertex3fv(&box2.x); glVertex3fv(&box3.x);
		glVertex3fv(&box7.x); glVertex3fv(&box6.x);	glVertex3fv(&box5.x); glVertex3fv(&box4.x);
		glVertex3fv(&box4.x); glVertex3fv(&box5.x);	glVertex3fv(&box1.x); glVertex3fv(&box0.x);
		glVertex3fv(&box5.x); glVertex3fv(&box6.x);	glVertex3fv(&box2.x); glVertex3fv(&box1.x);
		glVertex3fv(&box6.x); glVertex3fv(&box7.x);	glVertex3fv(&box3.x); glVertex3fv(&box2.x);
		glVertex3fv(&box7.x); glVertex3fv(&box4.x);	glVertex3fv(&box0.x); glVertex3fv(&box3.x);
		glEnd();
	}
	else {
		glBegin(GL_LINES);
		glVertex3fv(&box0.x); glVertex3fv(&box1.x);
		glVertex3fv(&box1.x); glVertex3fv(&box2.x);
		glVertex3fv(&box2.x); glVertex3fv(&box3.x);
		glVertex3fv(&box3.x); glVertex3fv(&box0.x);
		glVertex3fv(&box4.x); glVertex3fv(&box5.x);
		glVertex3fv(&box5.x); glVertex3fv(&box6.x);
		glVertex3fv(&box6.x); glVertex3fv(&box7.x);
		glVertex3fv(&box7.x); glVertex3fv(&box4.x);
		glVertex3fv(&box0.x); glVertex3fv(&box4.x);
		glVertex3fv(&box1.x); glVertex3fv(&box5.x);
		glVertex3fv(&box2.x); glVertex3fv(&box6.x);
		glVertex3fv(&box3.x); glVertex3fv(&box7.x);
		glEnd();
	}
}

static std::minstd_rand colorValueGenerator;
static std::uniform_int_distribution colorValueDistribution(0, 0xFFFFFF);

void DrawPfNode(const PfRoom& room, int layer, int nodeIndex, int minX, int minZ, int maxX, int maxZ)
{
	if (nodeIndex == 0)
		return;
	if (nodeIndex > 0) {
		// not leaf
		const auto& node = room.nodes[nodeIndex];
		const auto cmp = node.comparison;
		if (cmp == 0 || cmp == 2 || cmp == 5 || cmp == 7) {
			DrawPfNode(room, layer, node.leftNodeIndex, minX, minZ, maxX, node.value);
			DrawPfNode(room, layer, node.rightNodeIndex, minX, node.value, maxX, maxZ);
		}
		else {
			DrawPfNode(room, layer, node.leftNodeIndex, minX, minZ, node.value, maxZ);
			DrawPfNode(room, layer, node.rightNodeIndex, node.value, minZ, maxX, maxZ);
		}
	}
	else {
		// leaf
		int color = colorValueDistribution(colorValueGenerator);
		glColor3ubv((uint8_t*)&color);
		DrawBox(room.minCoords + Vector3(minX, layer, minZ) * room.resolution,
			room.minCoords + Vector3(maxX, layer + 1, maxZ) * room.resolution, true);
	}
}

void RenderPathfinderInfo(const EditorState& editor)
{
	if (!editor.pathfinderObject || !editor.renderPfInfo)
		return;
	glDisable(GL_TEXTURE_2D);
	colorValueGenerator.seed();
	colorValueDistribution.reset();
	for (const auto& roomInst : editor.pfInfo.roomInstances) {
		auto& room = editor.pfInfo.rooms.at(roomInst.roomIndex);

		if (GameObject* roomObj = g_scene.rootobj->findByPath(roomInst.name)) {
			Matrix mat = roomObj->getGlobalTransform(g_scene.rootobj);
			glLoadMatrixf(mat.v);
		}
		else {
			glLoadIdentity();
		}

		glColor3f(0.0f, 0.5f, 1.0f);
		DrawBox(room.minCoords, room.maxCoords);
		static const Vector3 adjustVec = Vector3(1.0f, 1.0f, 1.0f) * 10.0f;
		glColor3f(1.0f, 0.5f, 0.0f);
		for (const auto& door : room.doors) {
			DrawBox(door.position - adjustVec, door.position + adjustVec);
		}
		const Vector3 numBlocks = (room.maxCoords - room.minCoords) / room.resolution;
		for (int layer = 0; layer < room.layers.size(); ++layer) {
			//glColor3f(0.5f, 1.0f, 0.5f);
			DrawPfNode(room, layer, room.layers[layer].startNodeIndex, 0, 0, (int)numBlocks.x, (int)numBlocks.z);
		}

		glColor3f(0.0f, 1.0f, 1.0f);
		for (auto& leaf : room.leafNodes) {
			Vector3 pos = room.minCoords + Vector3(leaf.centerX, leaf.centerY + 1.0f, leaf.centerZ) * room.resolution;
			DrawBox(pos - adjustVec, pos + adjustVec);
		}

		glColor3f(1.0f, 1.0f, 1.0f);
		glBegin(GL_LINES);
		for (auto& leaf : room.leafNodes) {
			for (int w = leaf.firstEdgeIndex; w < leaf.firstEdgeIndex + leaf.edgeCount; ++w) {
				const PfLeafNode& neighbour = room.leafNodes[room.leafEdges[w].neighborLeafNodeIndex];
				Vector3 start = room.minCoords + Vector3(leaf.centerX, leaf.centerY + 1.5f, leaf.centerZ) * room.resolution;
				Vector3 end = room.minCoords + Vector3(neighbour.centerX, neighbour.centerY + 1.5f, neighbour.centerZ) * room.resolution;
				glVertex3fv(&start.x);
				glVertex3fv(&end.x);
			}
		}
		glEnd();

		glColor3f(1.0f, 1.0f, 0.0f);
        glBegin(GL_LINE_STRIP);
		for (const auto& doorEdge : room.doorEdges) {
            for (int i = 0; i < doorEdge.numPathPoints; ++i) {
                Vector3 point = room.doorEdgePathPoints[doorEdge.firstPathPointIndex + i];
                point.y += 222.0f;
                glVertex3fv(&point.x);
            }
		}
        glEnd();
	}
	glLoadIdentity();
}
#include "PathfinderEditor.h"

#include "../gameobj.h"
#include "../PathfinderInfo.h"
#include "EditorWidgets.h"

#include "../imgui/imgui.h"

#include <algorithm>
#include <cmath>
#include <map>
#include <random>
#include <vector>

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <GL/gl.h>
#include <GL/glu.h>

struct Grid
{
	static const int bitsPerCell = 2;
	
	std::vector<bool> cells;
	int lengthX;
	int lengthY;
	int lengthZ;

	Grid(int lengthX, int lengthY, int lengthZ) :
		cells(static_cast<size_t>(lengthX) * lengthY * lengthZ * bitsPerCell, false),
		lengthX(lengthX), lengthY(lengthY), lengthZ(lengthZ)
	{
	}

	bool get(int x, int y, int z, int bitIndex) const {
		assert(x >= 0 && y >= 0 && z >= 0 && x < lengthX && y < lengthY && z < lengthZ);
		return cells[pos(x, y, z, bitIndex)];
	}
	void set(int x, int y, int z, int bitIndex, bool value) {
		assert(x >= 0 && y >= 0 && z >= 0 && x < lengthX && y < lengthY && z < lengthZ);
		cells[pos(x, y, z, bitIndex)] = value;
	}

private:
	size_t pos(int x, int y, int z, int bitIndex) const {
		return ((static_cast<size_t>(y) * lengthZ + z) * lengthX + x) * bitsPerCell + bitIndex;
	}
};

// Tests whether a triangle intersects a unit cube
// centered at 'center'.
static bool AISlop_TriangleBoxOverlap(
	Vector3 center,
	Vector3 v0,
	Vector3 v1,
	Vector3 v2)
{
	constexpr float halfSize = 0.5f;

	// Translate triangle relative to box center.
	v0 = v0 - center;
	v1 = v1 - center;
	v2 = v2 - center;

	Vector3 edges[3] = {
		v1 - v0,
		v2 - v1,
		v0 - v2
	};

	// Test projection overlap along an arbitrary axis.
	auto TestAxis = [&](Vector3 axis) -> bool
		{
			float p0 = v0.dot(axis);
			float p1 = v1.dot(axis);
			float p2 = v2.dot(axis);

			float minP = std::min({ p0, p1, p2 });
			float maxP = std::max({ p0, p1, p2 });

			// Projection radius of the unit cube.
			float r = halfSize * (
				std::abs(axis.x) +
				std::abs(axis.y) +
				std::abs(axis.z));

			return !(minP > r || maxP < -r);
		};

	// 1. Test the three box axes.
	if (!TestAxis({ 1, 0, 0 })) return false;
	if (!TestAxis({ 0, 1, 0 })) return false;
	if (!TestAxis({ 0, 0, 1 })) return false;

	// 2. Test the triangle's normal.
	Vector3 normal = edges[0].cross(edges[1]);

	if (!TestAxis(normal))
		return false;

	// 3. Test the 9 axes formed by crossing
	//    triangle edges with box axes.
	const Vector3 boxAxes[3] = {
		{ 1, 0, 0 },
		{ 0, 1, 0 },
		{ 0, 0, 1 }
	};

	for (const Vector3& edge : edges)
	{
		for (const Vector3& boxAxis : boxAxes)
		{
			Vector3 axis = edge.cross(boxAxis);

			if (!TestAxis(axis))
				return false;
		}
	}

	// No separating axis found.
	return true;
}

void AISlop_VoxelizeTriangle(Grid& grid, Vector3 v0, Vector3 v1, Vector3 v2, bool bitIndex)
{
	// Calculate triangle AABB.
	Vector3 minV = {
		std::min({ v0.x, v1.x, v2.x }),
		std::min({ v0.y, v1.y, v2.y }),
		std::min({ v0.z, v1.z, v2.z })
	};

	Vector3 maxV = {
		std::max({ v0.x, v1.x, v2.x }),
		std::max({ v0.y, v1.y, v2.y }),
		std::max({ v0.z, v1.z, v2.z })
	};

	// Reject triangles completely outside the grid.
	if (maxV.x < 0 || minV.x > grid.lengthX ||
		maxV.y < 0 || minV.y > grid.lengthY ||
		maxV.z < 0 || minV.z > grid.lengthZ)
		return;

	// Calculate candidate voxel bounds.
	// Include neighboring cells when the triangle
	// lies exactly on a voxel boundary.
	auto MinIndex = [](float v, int length) {
		double clamped = std::clamp(
			static_cast<double>(v), 0.0,
			static_cast<double>(length));
		return std::max(0, static_cast<int>(
			std::ceil(clamped)) - 1);
		};

	auto MaxIndex = [](float v, int length) {
		double clamped = std::clamp(
			static_cast<double>(v), 0.0,
			static_cast<double>(length));
		return std::min(length - 1,
			static_cast<int>(std::floor(clamped)));
		};

	int minX = MinIndex(minV.x, grid.lengthX);
	int minY = MinIndex(minV.y, grid.lengthY);
	int minZ = MinIndex(minV.z, grid.lengthZ);

	int maxX = MaxIndex(maxV.x, grid.lengthX);
	int maxY = MaxIndex(maxV.y, grid.lengthY);
	int maxZ = MaxIndex(maxV.z, grid.lengthZ);

	// Iterate over candidate voxels.
	for (int z = minZ; z <= maxZ; ++z) {
		for (int y = minY; y <= maxY; ++y) {
			for (int x = minX; x <= maxX; ++x) {
				Vector3 center = { x + 0.5f, y + 0.5f, z + 0.5f };
				if (AISlop_TriangleBoxOverlap(center, v0, v1, v2)) {
					grid.set(x, y, z, bitIndex, true);
				}
			}
		}
	}
}

void IterateMesh(GameObject* object, const std::function<void(const Mesh*, const Matrix&)>& callback, const Matrix& transform)
{
	if (object->mesh) {
		callback(object->mesh.get(), transform);
	}
	for (GameObject* child : object->subobj) {
		const Matrix childTransform = child->matrix * transform;
		IterateMesh(child, callback, childTransform);
	}
}

std::array<Vector3, 2> ComputeMeshBoundingBox(GameObject* object)
{
	constexpr float inf = std::numeric_limits<float>::infinity();
	Vector3 minVec(inf, inf, inf);
	Vector3 maxVec(-inf, -inf, -inf);
	const auto callback = [&](const Mesh* mesh, const Matrix& transform) {
		for (int i = 0; i < mesh->getNumVertices(); ++i) {
			const Vector3 vertex(mesh->vertices[3 * i + 0], mesh->vertices[3 * i + 1], mesh->vertices[3 * i + 2]);
			const Vector3 transformedVertex = vertex.transform(transform);
			for (int c = 0; c < 3; ++c) {
				minVec.coord[c] = std::min(minVec.coord[c], transformedVertex.coord[c]);
				maxVec.coord[c] = std::max(maxVec.coord[c], transformedVertex.coord[c]);
			}
		}
		};
	IterateMesh(object, callback, Matrix::getIdentity());
	return { minVec, maxVec };
}

void VoxelizeGameObject(GameObject* object, Grid& grid, const Vector3& origin, const Vector3& resolution) {
	enum SurfaceType {
		Floor,
		Wall,
		Ceiling
	};
	const auto tr = [&](const Vector3& vec, const Matrix& transform) {
		return (vec.transform(transform) - origin) / resolution;
		};
	const auto surfaceType = [&](const Vector3& v0, const Vector3& v1, const Vector3& v2) {
		const float dy = (v2 - v0).cross(v1 - v0).normal().y;
		if (dy >= 0.3f) return Floor;
		if (dy > -0.3f) return Wall;
		return Ceiling;
		};
	const auto callback = [&](const Mesh* mesh, const Matrix& transform) {
		for (int i = 0; i < mesh->getNumTris(); ++i) {
			const int index0 = mesh->triindices[3 * i + 0] >> 1;
			const int index1 = mesh->triindices[3 * i + 1] >> 1;
			const int index2 = mesh->triindices[3 * i + 2] >> 1;
			const Vector3 v0(mesh->vertices[3 * index0 + 0], mesh->vertices[3 * index0 + 1], mesh->vertices[3 * index0 + 2]);
			const Vector3 v1(mesh->vertices[3 * index1 + 0], mesh->vertices[3 * index1 + 1], mesh->vertices[3 * index1 + 2]);
			const Vector3 v2(mesh->vertices[3 * index2 + 0], mesh->vertices[3 * index2 + 1], mesh->vertices[3 * index2 + 2]);
			const SurfaceType type = surfaceType(v0, v1, v2);
			if (type == Floor) {
				AISlop_VoxelizeTriangle(grid, tr(v0, transform), tr(v1, transform), tr(v2, transform), 0);
			}
			else if (type == Wall) {
				AISlop_VoxelizeTriangle(grid, tr(v0, transform), tr(v1, transform), tr(v2, transform), 1);
		}
		}
		for (int i = 0; i < mesh->getNumQuads(); ++i) {
			const int index0 = mesh->quadindices[4 * i + 0] >> 1;
			const int index1 = mesh->quadindices[4 * i + 1] >> 1;
			const int index2 = mesh->quadindices[4 * i + 2] >> 1;
			const int index3 = mesh->quadindices[4 * i + 3] >> 1;
			const Vector3 v0(mesh->vertices[3 * index0 + 0], mesh->vertices[3 * index0 + 1], mesh->vertices[3 * index0 + 2]);
			const Vector3 v1(mesh->vertices[3 * index1 + 0], mesh->vertices[3 * index1 + 1], mesh->vertices[3 * index1 + 2]);
			const Vector3 v2(mesh->vertices[3 * index2 + 0], mesh->vertices[3 * index2 + 1], mesh->vertices[3 * index2 + 2]);
			const Vector3 v3(mesh->vertices[3 * index3 + 0], mesh->vertices[3 * index3 + 1], mesh->vertices[3 * index3 + 2]);
			const SurfaceType type = surfaceType(v0, v1, v2); 
			if (type == Floor) {
				AISlop_VoxelizeTriangle(grid, tr(v0, transform), tr(v1, transform), tr(v2, transform), 0);
				AISlop_VoxelizeTriangle(grid, tr(v0, transform), tr(v2, transform), tr(v3, transform), 0);
			}
			else if (type == Wall) {
				AISlop_VoxelizeTriangle(grid, tr(v0, transform), tr(v1, transform), tr(v2, transform), 1);
				AISlop_VoxelizeTriangle(grid, tr(v0, transform), tr(v2, transform), tr(v3, transform), 1);
		}
		}
		};
	IterateMesh(object, callback, Matrix::getIdentity());
}

bool cellValid(const Grid& grid, int x, int y, int z)
{
	return grid.get(x, y, z, 0) && !grid.get(x, y, z, 1);
}

int CreateQuadNode(PfRoom& room, const Grid& grid, int layer, int startX, int startZ, int endX, int endZ, bool compareZ = false)
{
	bool allZeros = true;
	bool allOnes = true;
	for (int z = startZ; z < endZ; ++z) {
		for (int x = startX; x < endX; ++x) {
			const bool value = cellValid(grid, x, layer, z);
			allZeros = allZeros && !value;
			allOnes = allOnes && value;
		}
	}

	assert(!(allZeros && allOnes));

	if (allZeros) {
		// no node
		return 0;
	}

	if (allOnes) {
		// leaf
		const int leafIndex = room.leafNodes.size();
		auto& leaf = room.leafNodes.emplace_back();

		const Vector3 vecMin(startX, layer, startZ);
		const Vector3 vecMax(endX, layer, endZ);
		const Vector3 center = vecMin + (vecMax - vecMin) * 0.5f;
		leaf.centerX = center.x;
		leaf.centerY = center.y;
		leaf.centerZ = center.z;

		return -leafIndex;
	}

	// reached only when numCells >= 2

	if (compareZ && endZ - startZ == 1) {
		compareZ = false;
	}
	else if (!compareZ && endX - startX == 1) {
		compareZ = true;
	}

	const int nodeIndex = room.nodes.size();
	room.nodes.emplace_back();
	if (compareZ) {
		const int centerZ = startZ + (endZ - startZ) / 2;
		room.nodes[nodeIndex].comparison = 0;
		room.nodes[nodeIndex].value = centerZ;
		room.nodes[nodeIndex].leftNodeIndex = CreateQuadNode(room, grid, layer, startX, startZ, endX, centerZ, false);
		room.nodes[nodeIndex].rightNodeIndex = CreateQuadNode(room, grid, layer, startX, centerZ, endX, endZ, false);
	}
	else {
		const int centerX = startX + (endX - startX) / 2;
		room.nodes[nodeIndex].comparison = 1;
		room.nodes[nodeIndex].value = centerX;
		room.nodes[nodeIndex].leftNodeIndex = CreateQuadNode(room, grid, layer, startX, startZ, centerX, endZ, true);
		room.nodes[nodeIndex].rightNodeIndex = CreateQuadNode(room, grid, layer, centerX, startZ, endX, endZ, true);
	}
	return nodeIndex;
}

int CreateQuadNodeRoot(PfRoom& room, const Grid& grid, int layer, int gridLengthX, int gridLengthZ)
{
	int minX = std::numeric_limits<int>::max();
	int minZ = std::numeric_limits<int>::max();
	int maxX = std::numeric_limits<int>::lowest();
	int maxZ = std::numeric_limits<int>::lowest();
	for (int z = 0; z < gridLengthZ; ++z) {
		for (int x = 0; x < gridLengthX; ++x) {
			if (cellValid(grid, x, layer, z)) {
				minX = std::min(minX, x);
				minZ = std::min(minZ, z);
				maxX = std::max(maxX, x);
				maxZ = std::max(maxZ, z);
			}
		}
	}

	if (minX == std::numeric_limits<int>::max()) {
		return 0;
	}

	const int nodeIndex = room.nodes.size();
	room.nodes.resize(room.nodes.size() + 4);

	const int subNodeIndex = CreateQuadNode(room, grid, layer, minX, minZ, maxX + 1, maxZ + 1);

	room.nodes[nodeIndex + 0].comparison = 1;
	room.nodes[nodeIndex + 0].value = minX;
	room.nodes[nodeIndex + 0].leftNodeIndex = 0;
	room.nodes[nodeIndex + 0].rightNodeIndex = nodeIndex + 1;
	room.nodes[nodeIndex + 1].comparison = 1;
	room.nodes[nodeIndex + 1].value = maxX;
	room.nodes[nodeIndex + 1].leftNodeIndex = nodeIndex + 2;
	room.nodes[nodeIndex + 1].rightNodeIndex = 0;
	room.nodes[nodeIndex + 2].comparison = 0;
	room.nodes[nodeIndex + 2].value = minZ;
	room.nodes[nodeIndex + 2].leftNodeIndex = 0;
	room.nodes[nodeIndex + 2].rightNodeIndex = nodeIndex + 3;
	room.nodes[nodeIndex + 3].comparison = 0;
	room.nodes[nodeIndex + 3].value = maxZ;
	room.nodes[nodeIndex + 3].leftNodeIndex = subNodeIndex;
	room.nodes[nodeIndex + 3].rightNodeIndex = 0;

	return nodeIndex;
}

void ConnectNeighbourNodes(PfRoom& pfRoom, int gridLengthX, int gridLengthZ)
{
	const int numLeaves = pfRoom.leafNodes.size();

	struct LeafExtraInfo {
		int layer, startX, startZ, endX, endZ;
	};
	std::vector<LeafExtraInfo> leafExtraInfos(numLeaves);

	auto collectExtra = [&](int nodeIndex, int layer, int startX, int startZ, int endX, int endZ, const auto& rec) -> void {
		if (nodeIndex < 0) {
			auto& extra = leafExtraInfos[-nodeIndex];
			extra.layer = layer;
			extra.startX = startX;
			extra.startZ = startZ;
			extra.endX = endX;
			extra.endZ = endZ;
		}
		else if (nodeIndex > 0) {
			const auto& node = pfRoom.nodes[nodeIndex];
			const auto cmp = node.comparison;
			if (cmp == 0 || cmp == 2 || cmp == 5 || cmp == 7) {
				rec(node.leftNodeIndex, layer, startX, startZ, endX, node.value, rec);
				rec(node.rightNodeIndex, layer, startX, node.value, endX, endZ, rec);
			}
			else {
				rec(node.leftNodeIndex, layer, startX, startZ, node.value, endZ, rec);
				rec(node.rightNodeIndex, layer, node.value, startZ, endX, endZ, rec);
			}
		}
		};
	for (int y = 0; y < pfRoom.layers.size(); ++y) {
		const auto& layer = pfRoom.layers[y];
		if (layer.startNodeIndex != 0) {
			collectExtra(layer.startNodeIndex, y, 0, 0, gridLengthX, gridLengthZ, collectExtra);
		}
	}

	std::multimap<int, int> edges;
	for (int i = 2; i < numLeaves; ++i) {
		const auto& extra1 = leafExtraInfos[i];
		for (int j = i + 1; j < numLeaves; ++j) {
			const auto& extra2 = leafExtraInfos[j];
			const bool intersectX = extra1.startX <= extra2.endX && extra1.endX >= extra2.startX;
			const bool intersectY = std::abs(extra1.layer - extra2.layer) <= 1;
			const bool intersectZ = extra1.startZ <= extra2.endZ && extra1.endZ >= extra2.startZ;
			if (intersectX && intersectY && intersectZ) {
				int edgesTouched = 0;
				if (extra1.startX == extra2.endX || extra1.endX == extra2.startX) edgesTouched += 1;
				//if (std::abs(extra1.layer - extra2.layer) == 1) edgesTouched += 1;
				if (extra1.startZ == extra2.endZ || extra1.endZ == extra2.startZ) edgesTouched += 1;
				if (edgesTouched == 1) {
				edges.insert({ i, j });
				edges.insert({ j, i });
			}
		}
	}
	}

	pfRoom.leafEdges.clear();

	for (int i = 0; i < numLeaves; ++i) {
		auto& leaf = pfRoom.leafNodes[i];
		leaf.firstEdgeIndex = pfRoom.leafEdges.size();
		leaf.edgeCount = 0;

		const auto [firstEdgeIt, lastEdgeIt] = edges.equal_range(i);
		for (auto it = firstEdgeIt; it != lastEdgeIt; ++it) {
			auto& edge = pfRoom.leafEdges.emplace_back();
			edge.neighborLeafNodeIndex = it->second;
			leaf.edgeCount += 1;

			const float dx = pfRoom.leafNodes[it->second].centerX - leaf.centerX;
			const float dy = pfRoom.leafNodes[it->second].centerY - leaf.centerY;
			const float dz = pfRoom.leafNodes[it->second].centerZ - leaf.centerZ;
			edge.cost = std::sqrt(dx * dx + dy * dy + dz * dz);
			assert(edge.cost >= 1.0f);
		}
	}
}

void GeneratePFRoom(PfInfo& pfInfo, GameObject* room)
{
	const std::string roomName = room->getPath(g_scene.rootobj);

	int roomIndex = -1;
	int roomInstanceIndex = -1;
	const auto it = std::find_if(pfInfo.roomInstances.begin(), pfInfo.roomInstances.end(),
		[&roomName](const PfRoomInstance& inst) {return inst.name == roomName; });
	if (it != pfInfo.roomInstances.end()) {
		roomInstanceIndex = it - pfInfo.roomInstances.begin();
		roomIndex = it->roomIndex;
	}
	else {
		roomIndex = pfInfo.rooms.size();
		roomInstanceIndex = pfInfo.roomInstances.size();
		pfInfo.roomInstances.emplace_back();
		pfInfo.rooms.emplace_back();
	}

	auto& pfRoomInst = pfInfo.roomInstances[roomInstanceIndex];
	pfRoomInst = {};
	pfRoomInst.roomIndex = roomIndex;
	pfRoomInst.name = roomName;

	const Vector3 resolution(50.0f, 50.0f, 50.0f);
	auto [minVec, maxVec] = ComputeMeshBoundingBox(room);
	minVec.y -= resolution.y * 2.5f; // add 2 bottom layers for "null" layers
	maxVec.y += resolution.y * 0.5f;
	const Vector3 meshLength = maxVec - minVec;
	const int gridLengthX = static_cast<int>(std::ceil(meshLength.x / resolution.x));
	const int gridLengthY = static_cast<int>(std::ceil(meshLength.y / resolution.y));
	const int gridLengthZ = static_cast<int>(std::ceil(meshLength.z / resolution.z));

	Grid grid(gridLengthX, gridLengthY+2, gridLengthZ);
	VoxelizeGameObject(room, grid, minVec, resolution);

	auto& pfRoom = pfInfo.rooms[roomIndex];
	pfRoom = {};
	pfRoom.minCoords = minVec;
	pfRoom.maxCoords = minVec + resolution * Vector3(gridLengthX, gridLengthY, gridLengthZ);
	pfRoom.resolution = resolution;
	pfRoom.unkString = roomName;

	pfRoom.nodes.resize(2);
	pfRoom.leafNodes.resize(2);

	pfRoom.layers.resize(gridLengthY);
	for (int y = 0; y < gridLengthY; ++y) {
		pfRoom.layers[y].startNodeIndex = CreateQuadNodeRoot(pfRoom, grid, y, gridLengthX, gridLengthZ);
	}

	ConnectNeighbourNodes(pfRoom, gridLengthX, gridLengthZ);
}

void AISlop_DisplayPfInfo(const PfInfo& info)
{
	// Display a Vector3 on one line.
	auto showVec3 = [](const char* name, const Vector3& v)
		{
			ImGui::Text("%s: (%.6f, %.6f, %.6f)", name, v.x, v.y, v.z);
		};

	// Rooms
	if (ImGui::TreeNode("Rooms", "Rooms (%zu)", info.rooms.size()))
	{
		for (size_t i = 0; i < info.rooms.size(); ++i)
		{
			const PfRoom& room = info.rooms[i];

			ImGui::PushID(static_cast<int>(i));

			if (ImGui::TreeNode(&room, "Room %zu", i))
			{
				showVec3("minCoords", room.minCoords);
				showVec3("maxCoords", room.maxCoords);
				showVec3("resolution", room.resolution);

				ImGui::Text("unkString: %s", room.unkString.c_str());

				// Leaf nodes
				if (ImGui::TreeNode("Leaf Nodes", "Leaf Nodes (%zu)", room.leafNodes.size()))
				{
					for (size_t j = 0; j < room.leafNodes.size(); ++j)
					{
						const PfLeafNode& node = room.leafNodes[j];

						ImGui::PushID(static_cast<int>(j));

						if (ImGui::TreeNode(&node, "Leaf Node %zu", j))
						{
							ImGui::Text("edgeCount: %d", node.edgeCount);
							ImGui::Text("firstEdgeIndex: %d", node.firstEdgeIndex);
							ImGui::Text("centerX: %.6f", node.centerX);
							ImGui::Text("centerZ: %.6f", node.centerZ);
							ImGui::Text("centerY: %.6f", node.centerY);
							ImGui::Text("unk6: %d", node.unk6);

							ImGui::TreePop();
						}

						ImGui::PopID();
					}

					ImGui::TreePop();
				}

				// Nodes
				if (ImGui::TreeNode("Nodes", "Nodes (%zu)", room.nodes.size()))
				{
					for (size_t j = 0; j < room.nodes.size(); ++j)
					{
						const PfNode& node = room.nodes[j];

						ImGui::PushID(static_cast<int>(j));

						if (ImGui::TreeNode(&node, "Node %zu", j))
						{
							ImGui::Text("value: %u", (unsigned)node.value);
							ImGui::Text("comparison: %u", (unsigned)node.comparison);
							ImGui::Text("leftNodeIndex: %d", node.leftNodeIndex);
							ImGui::Text("rightNodeIndex: %d", node.rightNodeIndex);

							ImGui::TreePop();
						}

						ImGui::PopID();
					}

					ImGui::TreePop();
				}

				// Layers
				if (ImGui::TreeNode("Layers", "Layers (%zu)", room.layers.size()))
				{
					for (size_t j = 0; j < room.layers.size(); ++j)
					{
						const PfLayer& layer = room.layers[j];

						ImGui::Text("[%zu] startNodeIndex: %d",
							j, layer.startNodeIndex);
					}

					ImGui::TreePop();
				}

				// Leaf edges
				if (ImGui::TreeNode("Leaf Edges", "Leaf Edges (%zu)", room.leafEdges.size()))
				{
					for (size_t j = 0; j < room.leafEdges.size(); ++j)
					{
						const PfLeafEdge& edge = room.leafEdges[j];

						ImGui::PushID(static_cast<int>(j));

						if (ImGui::TreeNode(&edge, "Leaf Edge %zu", j))
						{
							ImGui::Text("neighborLeafNodeIndex: %d",
								edge.neighborLeafNodeIndex);
							ImGui::Text("cost: %.6f", edge.cost);

							ImGui::TreePop();
						}

						ImGui::PopID();
					}

					ImGui::TreePop();
				}

				// Doors
				if (ImGui::TreeNode("Doors", "Doors (%zu)", room.doors.size()))
				{
					for (size_t j = 0; j < room.doors.size(); ++j)
					{
						const PfDoor& door = room.doors[j];

						ImGui::PushID(static_cast<int>(j));

						if (ImGui::TreeNode(&door, "Door %zu", j))
						{
							showVec3("position", door.position);
							ImGui::Text("unk: %.6f", door.unk);

							if (ImGui::TreeNode("addData"))
							{
								for (size_t k = 0; k < door.addData.size(); ++k)
								{
									ImGui::Text("[%zu]: %u (0x%02X)",
										k,
										(unsigned)door.addData[k],
										(unsigned)door.addData[k]);
								}

								ImGui::TreePop();
							}

							ImGui::TreePop();
						}

						ImGui::PopID();
					}

					ImGui::TreePop();
				}

				// Door edges
				if (ImGui::TreeNode("Door Edges", "Door Edges (%zu)", room.doorEdges.size()))
				{
					for (size_t j = 0; j < room.doorEdges.size(); ++j)
					{
						const PfDoorsEdge& edge = room.doorEdges[j];

						ImGui::PushID(static_cast<int>(j));

						if (ImGui::TreeNode(&edge, "Door Edge %zu", j))
						{
							ImGui::Text("cost: %.6f", edge.cost);
							ImGui::Text("firstPathPointIndex: %d", edge.firstPathPointIndex);
							ImGui::Text("numPathPoints: %d", edge.numPathPoints);

							ImGui::TreePop();
						}

						ImGui::PopID();
					}

					ImGui::TreePop();
				}

				// Kongs
				if (ImGui::TreeNode("Door Edge Path Points", "Door Edge Path Points (%zu)", room.doorEdgePathPoints.size()))
				{
					for (size_t j = 0; j < room.doorEdgePathPoints.size(); ++j)
					{
						const auto& point = room.doorEdgePathPoints[j];
						ImGui::Text("Point %3zu: (%.6f, %.6f, %.6f)", j, point.x, point.y, point.z);
					}

					ImGui::TreePop();
				}

				ImGui::TreePop();
			}

			ImGui::PopID();
		}

		ImGui::TreePop();
	}

	// Room instances
	if (ImGui::TreeNode("Room Instances", "Room Instances (%zu)", info.roomInstances.size()))
	{
		for (size_t i = 0; i < info.roomInstances.size(); ++i)
		{
			const PfRoomInstance& instance = info.roomInstances[i];

			ImGui::PushID(static_cast<int>(i));

			if (ImGui::TreeNode(&instance, "Room Instance %zu", i))
			{
				ImGui::Text("name: %s", instance.name.c_str());
				ImGui::Text("roomIndex: %d", instance.roomIndex);

				if (ImGui::TreeNode("Door Instance Indices", "Door Instance Indices (%zu)",
					instance.doorInstanceIndices.size()))
				{
					for (size_t j = 0; j < instance.doorInstanceIndices.size(); ++j)
					{
						ImGui::Text("[%zu]: %d",
							j, instance.doorInstanceIndices[j]);
					}

					ImGui::TreePop();
				}

				ImGui::TreePop();
			}

			ImGui::PopID();
		}

		ImGui::TreePop();
	}

	// Door instances
	if (ImGui::TreeNode("Door Instances", "Door Instances (%zu)", info.doorInstances.size()))
	{
		for (size_t i = 0; i < info.doorInstances.size(); ++i)
		{
			const PfDoorInstance& instance = info.doorInstances[i];

			ImGui::Text("Door Instance %zu (%3i,%3i) <-> (%3i,%3i)",
				i, instance.roomIndex1, instance.doorIndex1, instance.roomIndex2, instance.doorIndex2);
		}

		ImGui::TreePop();
	}

	// Final value
	ImGui::Text("lastValue: %u (0x%08X)",
		(unsigned)info.lastValue,
		(unsigned)info.lastValue);
}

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
		//ImGui::Text("Num rooms: %zu", editor.pfInfo.rooms.size());
		//ImGui::Text("Num room instances: %zu", editor.pfInfo.roomInstances.size());
		//ImGui::Text("Num door instances: %zu", editor.pfInfo.doorInstances.size());
		//ImGui::Text("Last value: %u", editor.pfInfo.lastValue);
		//ImGui::Separator();
		//for (size_t i = 0; i < editor.pfInfo.roomInstances.size(); ++i) {
		//	auto& roomInst = editor.pfInfo.roomInstances[i];
		//	auto& room = editor.pfInfo.rooms.at(roomInst.roomIndex);
		//	if (ImGui::TreeNode((void*)i, "%s", roomInst.name.c_str())) {
		//		IGStdStringInput("Name", roomInst.name);
		//		Vector3 oldCoords = room.minCoords;
		//		if (ImGui::DragFloat3("minCoords", &room.minCoords.x)) {
		//			room.maxCoords += room.minCoords - oldCoords;
		//		}
		//		ImGui::TreePop();
		//	}
		//}
		AISlop_DisplayPfInfo(editor.pfInfo);
		const int selectedObjType = editor.selobj ? editor.selobj->type : -1;
		ImGui::BeginDisabled(selectedObjType != 1 && selectedObjType != 33);
		if (ImGui::Button("New PF Room from selected room object")) {
			//ImGui::OpenPopup("NewPfRoom");
			GeneratePFRoom(editor.pfInfo, editor.selobj);
		}
		ImGui::EndDisabled();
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
		for (const auto& doorEdge : room.doorEdges) {
			glBegin(GL_LINE_STRIP);
			for (int i = 0; i < doorEdge.numPathPoints; ++i) {
				Vector3 point = room.doorEdgePathPoints[doorEdge.firstPathPointIndex + i];
				point.y += 222.0f;
				glVertex3fv(&point.x);
			}
			glEnd();
		}
	}
	glLoadIdentity();
}
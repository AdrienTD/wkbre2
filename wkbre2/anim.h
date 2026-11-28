// wkbre2 - WK Engine Reimplementation
// (C) 2021 AdrienTD
// Licensed under the GNU General Public License 3

#pragma once

#include <cstdint>
#include <string>
#include <array>
#include "mesh.h"

struct Anim
{
	struct AnimPosCoord
	{
		uint32_t numFrames;
		DynArray<uint32_t> frameTimes;
		DynArray<DynArray<uint32_t>> verts;
		DynArray<float> vertadd, vertmul;
	};

	struct AnimAttachPoint
	{
		uint32_t numFrames;
		DynArray<uint32_t> frameTimes;
		DynArray<AttachmentPointState> states;
		size_t getAPFrame(uint32_t animTime);
	};

	struct Normals {
		uint32_t numFrames;
		DynArray<uint32_t> frameTimes;
		uint32_t numNormals;
		DynArray<DynArray<uint8_t>> norms;
	};

	std::string meshname;
	uint32_t duration;
	Vector3 sphereCenter; float sphereRadius;
	uint32_t numVertices;
	std::array<AnimPosCoord,3> coords;
	DynArray<AnimAttachPoint> attachPoints;
	Normals normalFrames;

	void load(const char *filename);
	const float* interpolate(uint32_t animTime);
	AttachmentPointState getAPState(size_t index, uint32_t animTime);
	const Vector3* interpolateNormals(uint32_t animTime);
	std::array<Vector3, 2> interpolateBoundingBox(uint32_t animTime);

	Anim() {}
	Anim(const char *filename) { load(filename); }
};

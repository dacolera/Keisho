/*
	Copyright 2022 flyinghead

	This file is part of Flycast.

    Flycast is free software: you can redistribute it and/or modify
    it under the terms of the GNU General Public License as published by
    the Free Software Foundation, either version 2 of the License, or
    (at your option) any later version.

    Flycast is distributed in the hope that it will be useful,
    but WITHOUT ANY WARRANTY; without even the implied warranty of
    MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
    GNU General Public License for more details.

    You should have received a copy of the GNU General Public License
    along with Flycast.  If not, see <https://www.gnu.org/licenses/>.
 */
#include "ta_ctx.h"
#include "pvr_mem.h"
#include <algorithm>
#include <glm/glm.hpp>
#include <glm/gtc/type_ptr.hpp>

//
// Check if a vertex has NaN or huge x,y,z values
//
static bool is_vertex_inf(const Vertex& vtx)
{
	// manic panic ghosts needs 1.0e25f for x and y
	return std::isnan(vtx.x) || fabsf(vtx.x) > 1e25f
			|| std::isnan(vtx.y) || fabsf(vtx.y) > 1e25f
			|| std::isnan(vtx.z) || vtx.z > 3.4e37f;
}

static float minZ(const Vertex *v, const u32 *mod)
{
	return std::min(std::min(v[mod[0]].z, v[mod[1]].z), v[mod[2]].z);
}

static float getProjectedZ(const Vertex *v, const float *mat)
{
	// -1 / z
	return -1 / (mat[2] * v->x + mat[1 * 4 + 2] * v->y + mat[2 * 4 + 2] * v->z + mat[3 * 4 + 2]);
}

// Keisho: sortTriangles() below is a rewrite of Flycast's (kept after it as
// the reference, built with KEISHO_SORT_VERIFY to compare the two pass by
// pass). The order is the same: the reference's stable merge sort of 20-byte
// records by depth becomes a stable radix sort of 8-byte keys, and the lists
// are written through pointers instead of grown an element at a time.

struct SortTri
{
	u32 vid[3];
	u32 pid;
};

struct SortKey
{
	u32 key;	// the depth, as an integer that orders the same way
	u32 tri;
};

// An integer that compares as the float does. Both zeroes are one value, as
// they are for operator<, so the stable order between them is kept.
static inline u32 depthKey(float z)
{
	z += 0.f;	// -0 -> +0
	u32 bits;
	memcpy(&bits, &z, sizeof(bits));
	return (bits & 0x80000000) ? ~bits : bits | 0x80000000;
}

// Stable sort by key: least significant digit first, three passes.
static void sortKeys(std::vector<SortKey>& keys, std::vector<SortKey>& scratch, size_t count)
{
	if (count < 2)
		return;
	if (count < 128)
	{
		std::stable_sort(keys.begin(), keys.begin() + count,
				[](const SortKey& left, const SortKey& right) { return left.key < right.key; });
		return;
	}
	constexpr u32 Bits[3] = { 11, 11, 10 };
	u32 histogram[3][2048] = {};
	for (size_t i = 0; i < count; i++)
	{
		const u32 key = keys[i].key;
		histogram[0][key & 0x7ff]++;
		histogram[1][(key >> 11) & 0x7ff]++;
		histogram[2][key >> 22]++;
	}
	SortKey *src = keys.data();
	SortKey *dst = scratch.data();
	u32 shift = 0;
	for (int pass = 0; pass < 3; pass++)
	{
		const u32 mask = (1u << Bits[pass]) - 1;
		u32 *hist = histogram[pass];
		u32 sum = 0;
		for (u32 i = 0; i <= mask; i++)
		{
			const u32 n = hist[i];
			hist[i] = sum;
			sum += n;
		}
		for (size_t i = 0; i < count; i++)
			dst[hist[(src[i].key >> shift) & mask]++] = src[i];
		std::swap(src, dst);
		shift += Bits[pass];
	}
	// Three passes: the sorted keys are in the scratch vector.
	keys.swap(scratch);
}


static void sortTrianglesImpl(rend_context& ctx, RenderPass& pass, const RenderPass& previousPass)
{
	int first = previousPass.tr_count;
	int count = pass.tr_count - first;
	if (count == 0)
		return;

	const PolyParam * const pp_base = &ctx.global_param_tr[first];
	const PolyParam * const pp_end = pp_base + count;

	// All the triangles, with their polygon and vertices, and their depth
	static std::vector<SortTri> triangles;
	static std::vector<SortKey> keys;
	static std::vector<SortKey> scratch;

	// A strip of n vertices gives n - 2 triangles at most
	size_t room = 0;
	for (const PolyParam *pp = pp_base; pp != pp_end; pp++)
		if (pp->count >= 3)
			room += pp->count - 2;
	if (triangles.size() < room)
	{
		triangles.resize(room);
		keys.resize(room);
		scratch.resize(room);
	}

	const Vertex * const verts = ctx.verts.data();
	SortTri *tri = triangles.data();
	SortKey *key = keys.data();
	u32 triCount = 0;

	for (const PolyParam *pp = pp_base; pp != pp_end; pp++)
	{
		if (pp->count < 3)
			continue;

		const u32 pid = (u32)(pp - pp_base);
		const Vertex * const strip = verts + pp->first;
		const u32 stripFirst = pp->first;

		if (pp->isNaomi2())
		{
			const float * const mat = ctx.matrices[pp->mvMatrix].mat;
			u32 i0 = 0, i1 = 1;
			float z0 = getProjectedZ(strip, mat);
			float z1 = getProjectedZ(strip + 1, mat);
			for (u32 i = 2; i < pp->count; i++)
			{
				float z2 = getProjectedZ(strip + i, mat);
				tri->vid[0] = stripFirst + i0;
				tri->vid[1] = stripFirst + i1;
				tri->vid[2] = stripFirst + i;
				tri->pid = pid;
				tri++;
				key->key = depthKey(std::min(z0, std::min(z1, z2)));
				key->tri = triCount++;
				key++;
				z0 = z1;
				z1 = z2;
				if (i & 1)
					i1 = i;
				else
					i0 = i;
			}
		}
		else
		{
			const Vertex *v0 = strip;
			const Vertex *v1 = strip + 1;
			if (is_vertex_inf(*v0))
				v0 = nullptr;
			if (is_vertex_inf(*v1))
				v1 = nullptr;
			for (u32 i = 2; i < pp->count; i++)
			{
				const Vertex *v2 = strip + i;
				if (is_vertex_inf(*v2))
					v2 = nullptr;
				if (v0 != nullptr && v1 != nullptr && v2 != nullptr)
				{
					tri->vid[0] = (u32)(v0 - verts);
					tri->vid[1] = (u32)(v1 - verts);
					tri->vid[2] = (u32)(v2 - verts);
					tri->pid = pid;
					key->key = depthKey(minZ(verts, tri->vid));
					key->tri = triCount++;
					tri++;
					key++;
				}
				if (i & 1)
					v1 = v2;
				else
					v0 = v2;
			}
		}
	}

	sortKeys(keys, scratch, triCount);

	const int idxSize = ctx.idx.size();
	if (triCount == 0)
	{
		// Add a dummy one to signal we're using sorted triangles
		ctx.sortedTriangles.push_back({ (u32)(&pp_base[0] - &ctx.global_param_tr[0]), 0, 0});
		pass.sorted_tr_count = ctx.sortedTriangles.size();
		return;
	}

	// Re-assemble them into drawing commands, merging the polygons of
	// neighbouring triangles when they are actually equal
	ctx.idx.resize(idxSize + (size_t)triCount * 3);
	u32 *idxOut = ctx.idx.data() + idxSize;
	const SortKey *sorted = keys.data();
	tri = triangles.data();
	const u32 polyBase = (u32)(pp_base - &ctx.global_param_tr[0]);
	u32 prevPid = ~0u;	// the previous triangle's polygon, after merging

	for (u32 i = 0; i < triCount; i++)
	{
		const SortTri& t = tri[sorted[i].tri];
		idxOut[0] = t.vid[0];
		idxOut[1] = t.vid[1];
		idxOut[2] = t.vid[2];
		idxOut += 3;

		u32 pid = t.pid;
		if (pid != prevPid && prevPid != ~0u)
		{
			const PolyParam& curPoly = pp_base[pid];
			const PolyParam& prevPoly = pp_base[prevPid];
			if (curPoly.equivalentIgnoreCullingDirection(prevPoly)
					&& (curPoly.isp.CullMode < 2 || curPoly.isp.CullMode == prevPoly.isp.CullMode))
				pid = prevPid;
		}
		if (pid != prevPid)
		{
			const u32 firstIdx = (u32)(idxSize + i * 3);
			if (prevPid != ~0u)
			{
				SortedTriangle& last = ctx.sortedTriangles.back();
				last.count = firstIdx - last.first;
			}
			ctx.sortedTriangles.push_back({ polyBase + pid, firstIdx, 0 });
			prevPid = pid;
		}
	}
	SortedTriangle& last = ctx.sortedTriangles.back();
	last.count = idxSize + triCount * 3 - last.first;
	pass.sorted_tr_count = ctx.sortedTriangles.size();
}

#ifdef KEISHO_SORT_VERIFY
struct IndexTrig
{
	IndexTrig() = default;
	IndexTrig(u32 pid, u32 v0, u32 v1, u32 v2) : pid(pid), z(0) {
		vid[0] = v0;
		vid[1] = v1;
		vid[2] = v2;
	}

	u32 vid[3];
	u32 pid;
	f32 z;
};


static bool operator<(const IndexTrig& left, const IndexTrig& right)
{
	return left.z < right.z;
}


static void sortTrianglesRef(rend_context& ctx, RenderPass& pass, const RenderPass& previousPass,
		int idxSize, std::vector<u32>& refIdx, std::vector<SortedTriangle>& refSorted)
{
	int first = previousPass.tr_count;
	int count = pass.tr_count - first;
	if (count == 0)
		return;

	const PolyParam * const pp_base = &ctx.global_param_tr[first];
	const PolyParam * const pp_end = pp_base + count;

	//make lists of all triangles, with their pid and vid
	static std::vector<IndexTrig> triangleList;

	int vtx_count = ctx.verts.size() - pp_base->first;
	triangleList.reserve(vtx_count);
	triangleList.clear();

	for (const PolyParam *pp = pp_base; pp != pp_end; pp++)
	{
		if (pp->count < 3)
			continue;

		const Vertex *v0 = &ctx.verts[pp->first];
		const Vertex *v1 = &ctx.verts[pp->first + 1];
		float z0 = 0, z1 = 0;

		if (pp->isNaomi2())
		{
			z0 = getProjectedZ(v0, ctx.matrices[pp->mvMatrix].mat);
			z1 = getProjectedZ(v1, ctx.matrices[pp->mvMatrix].mat);
		}
		else
		{
			if (is_vertex_inf(*v0))
				v0 = nullptr;
			if (is_vertex_inf(*v1))
				v1 = nullptr;
		}
		for (u32 i = 2; i < pp->count; i++)
		{
			const Vertex *v2 = &ctx.verts[pp->first + i];
			if (!pp->isNaomi2() && is_vertex_inf(*v2))
				v2 = nullptr;
			if (v0 != nullptr && v1 != nullptr && v2 != nullptr)
			{
				triangleList.emplace_back((u32)(pp - pp_base),
						(u32)(v0 - &ctx.verts[0]), (u32)(v1 - &ctx.verts[0]), (u32)(v2 - &ctx.verts[0]));
				if (pp->isNaomi2())
				{
					float z2 = getProjectedZ(v2, ctx.matrices[pp->mvMatrix].mat);
					triangleList.back().z = std::min(z0, std::min(z1, z2));
					z0 = z1;
					z1 = z2;
				}
				else
				{
					triangleList.back().z = minZ(&ctx.verts[0], triangleList.back().vid);
				}
			}
			if (i & 1)
				v1 = v2;
			else
				v0 = v2;
		}
	}

	//sort them
	std::stable_sort(triangleList.begin(), triangleList.end());

	//Merge pids/draw cmds if two different pids are actually equal
	for (size_t k = 1; k < triangleList.size(); k++)
		if (triangleList[k].pid != triangleList[k - 1].pid)
		{
			const PolyParam& curPoly = pp_base[triangleList[k].pid];
			const PolyParam& prevPoly = pp_base[triangleList[k - 1].pid];
			if (curPoly.equivalentIgnoreCullingDirection(prevPoly)
					&& (curPoly.isp.CullMode < 2 || curPoly.isp.CullMode == prevPoly.isp.CullMode))
				triangleList[k].pid = triangleList[k - 1].pid;
		}

	//re-assemble them into drawing commands

	int idx = -1;

	for (size_t i = 0; i < triangleList.size(); i++)
	{
		int pid = triangleList[i].pid;
		u32* midx = triangleList[i].vid;

		refIdx.emplace_back(midx[0]);
		refIdx.emplace_back(midx[1]);
		refIdx.emplace_back(midx[2]);

		if (idx != pid)
		{
			SortedTriangle cur = { (u32)(&pp_base[pid] - &ctx.global_param_tr[0]), (u32)(idxSize + i * 3), 0 };

			if (idx != -1)
			{
				SortedTriangle& last = refSorted.back();
				last.count = cur.first - last.first;
			}

			refSorted.push_back(cur);
			idx = pid;
		}
	}

	if (!triangleList.empty())
	{
		SortedTriangle& last = refSorted.back();
		last.count = idxSize + triangleList.size() * 3 - last.first;
	}
	else
	{
		// Add a dummy one to signal we're using sorted triangles
		refSorted.push_back({ (u32)(&pp_base[0] - &ctx.global_param_tr[0]), 0, 0});
	}

#if PRINT_SORT_STATS
	printf("Reassembled into %d from %d\n", (int)refSorted.size(), pp_end - pp_base);
#endif
}

#endif // KEISHO_SORT_VERIFY

void sortTriangles(rend_context& ctx, RenderPass& pass, const RenderPass& previousPass)
{
#ifdef KEISHO_SORT_VERIFY
	const size_t idxSize = ctx.idx.size();
	const size_t sortedSize = ctx.sortedTriangles.size();
#endif
	sortTrianglesImpl(ctx, pass, previousPass);
#ifdef KEISHO_SORT_VERIFY
	static std::vector<u32> refIdx;
	static std::vector<SortedTriangle> refSorted;
	static u64 passes, triangles, mismatches;
	refIdx.clear();
	refSorted.clear();
	sortTrianglesRef(ctx, pass, previousPass, (int)idxSize, refIdx, refSorted);
	const bool same = refIdx.size() == ctx.idx.size() - idxSize
			&& refSorted.size() == ctx.sortedTriangles.size() - sortedSize
			&& (refIdx.empty() || memcmp(refIdx.data(), &ctx.idx[idxSize], refIdx.size() * sizeof(u32)) == 0)
			&& (refSorted.empty() || memcmp(refSorted.data(), &ctx.sortedTriangles[sortedSize], refSorted.size() * sizeof(SortedTriangle)) == 0);
	passes++;
	triangles += refIdx.size() / 3;
	static u64 cleanMismatches;
	if (!same)
	{
		size_t firstDiff = 0;
		while (firstDiff < refIdx.size() && firstDiff < ctx.idx.size() - idxSize && refIdx[firstDiff] == ctx.idx[idxSize + firstDiff])
			firstDiff++;
		size_t nans = 0, infs = 0;
		const PolyParam *pb = &ctx.global_param_tr[previousPass.tr_count];
		for (const PolyParam *pp = pb; pp != pb + (pass.tr_count - previousPass.tr_count); pp++)
			for (u32 i = 0; i < pp->count; i++)
			{
				float z = pp->isNaomi2() ? getProjectedZ(&ctx.verts[pp->first + i], ctx.matrices[pp->mvMatrix].mat) : ctx.verts[pp->first + i].z;
				nans += std::isnan(z);
				infs += std::isinf(z);
			}
		if (nans == 0)
		{
			cleanMismatches++;
			fprintf(stderr, "SORT VERIFY: first index difference at %zu of %zu, %zu NaN depths, %zu infinite\n", firstDiff, refIdx.size(), nans, infs);
		}
	}
	if (!same && mismatches++ < 3)
		fprintf(stderr, "SORT VERIFY: mismatch, %zu triangles (reference %zu), %zu draws (reference %zu)\n",
				(ctx.idx.size() - idxSize) / 3, refIdx.size() / 3, ctx.sortedTriangles.size() - sortedSize, refSorted.size());
	if ((passes % 2000) == 0)
		fprintf(stderr, "SORT VERIFY: %llu passes, %llu triangles, %llu mismatches, %llu of them without a NaN depth\n",
				(unsigned long long)passes, (unsigned long long)triangles, (unsigned long long)mismatches, (unsigned long long)cleanMismatches);
#endif
}

static bool operator<(const PolyParam& left, const PolyParam& right)
{
	return left.zvZ < right.zvZ;
}

void sortPolyParams(std::vector<PolyParam>& polys, int first, int end, rend_context& ctx)
{
	if (end - first <= 1)
		return;

	PolyParam * const pp_end = polys.data() + end;

	for (PolyParam *pp = &polys[first]; pp != pp_end; pp++)
	{
		if (pp->count < 3)
		{
			pp->zvZ = 0;
		}
		else
		{
			Vertex *vtx = &ctx.verts[pp->first];
			Vertex *vtx_end = vtx + pp->count;

			if (pp->isNaomi2())
			{
				glm::mat4 mvMat = glm::make_mat4(ctx.matrices[pp->mvMatrix].mat);
				glm::vec3 min{ 1e38f, 1e38f, 1e38f };
				glm::vec3 max{ -1e38f, -1e38f, -1e38f };
				while (vtx != vtx_end)
				{
					glm::vec3 pos{ vtx->x, vtx->y, vtx->z };
					min = glm::min(min, pos);
					max = glm::max(max, pos);
					vtx++;
				}
				glm::vec4 center((min + max) / 2.f, 1);
				glm::vec4 extents(max - glm::vec3(center), 0);
				// transform
				center = mvMat * center;
				glm::vec3 extentX = mvMat * glm::vec4(extents.x, 0, 0, 0);
				glm::vec3 extentY = mvMat * glm::vec4(0, extents.y, 0, 0);
				glm::vec3 extentZ = mvMat * glm::vec4(0, 0, extents.z, 0);
				// new AA extents
				glm::vec3 newExtent = glm::abs(extentX) + glm::abs(extentY) + glm::abs(extentZ);

				min = glm::vec3(center) - newExtent;
				max = glm::vec3(center) + newExtent;

				// project
				pp->zvZ = -1 / std::min(min.z, max.z);
			}
			else
			{
				u32 zv = 0xFFFFFFFF;
				while (vtx != vtx_end)
				{
					zv = std::min(zv, (u32&)vtx->z);
					vtx++;
				}

				pp->zvZ = (f32&)zv;
			}
		}
	}

	std::stable_sort(&polys[first], pp_end);
}

void getRegionTileAddrAndSize(u32& address, u32& size)
{
	address = REGION_BASE;
	const bool type1_tile = ((FPU_PARAM_CFG >> 21) & 1) == 0;
	size = (type1_tile ? 5 : 6) * 4;
	bool empty_first_region = true;
	for (int i = type1_tile ? 4 : 5; i > 0; i--)
		if ((pvr_read32p<u32>(address + i * 4) & 0x80000000) == 0)
		{
			empty_first_region = false;
			break;
		}
	if (empty_first_region)
		address += size;
	RegionArrayTile tile;
	tile.full = pvr_read32p<u32>(address);
	if (tile.PreSort)
		// Windows CE weirdness
		size = 6 * 4;
}

int getTAContextAddresses(u32 *addresses)
{
	u32 addr;
	u32 tile_size;
	getRegionTileAddrAndSize(addr, tile_size);

	RegionArrayTile tile;
	tile.full = pvr_read32p<u32>(addr);
	u32 x = tile.X;
	u32 y = tile.Y;
	u32 count = 0;
	do {
		tile.full = pvr_read32p<u32>(addr);
		if (tile.X != x || tile.Y != y)
			break;
		// Try the opaque pointer
		u32 opbAddr = pvr_read32p<u32>(addr + 4);
		if (opbAddr & 0x80000000)
		{
			// Try the translucent pointer
			opbAddr = pvr_read32p<u32>(addr + 12);
			if (opbAddr & 0x80000000)
			{
				// Try the punch-through pointer
				if (tile_size >= 24)
					opbAddr = pvr_read32p<u32>(addr + 20);
				if (opbAddr & 0x80000000)
				{
					INFO_LOG(PVR, "Can't find any non-null OPB for pass %d", count);
					break;
				}
			}
		}
		addresses[count++] = pvr_read32p<u32>(opbAddr);
		addr += tile_size;
	} while (!tile.LastRegion && count < MAX_PASSES);

	return count;
}

void fix_texture_bleeding(const std::vector<PolyParam>& polys, int first, int end, rend_context& ctx)
{
	auto pp_end = polys.begin() + end;
	for (auto pp = polys.begin() + first; pp != pp_end; ++pp)
	{
		if (!pp->pcw.Texture || pp->count < 3 || pp->isNaomi2())
			continue;
		// Find polygons that are facing the camera (constant z)
		// and only use 0 and 1 for U and V (some tolerance around 1 for SA2)
		// then apply a half-pixel correction on U and V.
		const u32 last = pp->first + pp->count;
		bool need_fixing = true;
		float z = 0.f;
		for (u32 idx = pp->first; idx < last && need_fixing; idx++)
		{
			Vertex& vtx = ctx.verts[idx];

			if (vtx.u != 0.f && (vtx.u <= 0.995f || vtx.u > 1.f))
				need_fixing = false;
			else if (vtx.v != 0.f && (vtx.v <= 0.995f || vtx.v > 1.f))
				need_fixing = false;
			else if (idx == pp->first)
				z = vtx.z;
			else if (z != vtx.z)
				need_fixing = false;
		}
		if (!need_fixing)
			continue;
		u32 tex_width = 8 << pp->tsp.TexU;
		u32 tex_height = 8 << pp->tsp.TexV;
		for (u32 idx = pp->first; idx < last; idx++)
		{
			Vertex& vtx = ctx.verts[idx];
			if (vtx.u > 0.995f)
				vtx.u = 1.f;
			vtx.u = (0.5f + vtx.u * (tex_width - 1)) / tex_width;
			if (vtx.v > 0.995f)
				vtx.v = 1.f;
			vtx.v = (0.5f + vtx.v * (tex_height - 1)) / tex_height;
		}
	}
}

//
// Create the vertex index, eliminating invalid vertices and merging strips when possible.
// Use primitive restart when merging strips.
//
void makePrimRestartIndex(std::vector<PolyParam>& polys, int first, int end, bool merge, rend_context& ctx)
{
	if (first >= (int)polys.size())
		return;
	PolyParam *last_poly = nullptr;
	const PolyParam *end_poly = polys.data() + end;
	for (PolyParam *poly = &polys[first]; poly != end_poly; poly++)
	{
		int first_index;
		bool dupe_next_vtx = false;
		if (merge
				&& last_poly != nullptr
				&& last_poly->count != 0
				&& poly->equivalentIgnoreCullingDirection(*last_poly))
		{
			ctx.idx.push_back(~0);
			dupe_next_vtx = poly->isp.CullMode >= 2 && poly->isp.CullMode != last_poly->isp.CullMode;
			first_index = last_poly->first;
		}
		else
		{
			last_poly = poly;
			first_index = ctx.idx.size();
		}
		int last_good_vtx = -1;
		for (u32 i = 0; i < poly->count; i++)
		{
			const Vertex& vtx = ctx.verts[poly->first + i];
			if (!poly->isNaomi2() && is_vertex_inf(vtx))
			{
				bool odd = i & 1;
				while (i < poly->count - 1)
				{
					odd = !odd;
					const Vertex& next_vtx = ctx.verts[poly->first + i + 1];
					if (!is_vertex_inf(next_vtx))
					{
						if (poly->count - (i + 1) < 3)
							// skip remaining incomplete triangle
							i = poly->count - 1;
						else
						{
							if (last_good_vtx >= 0)
								// reset the strip
								ctx.idx.push_back(~0);
							if (odd && poly->isp.CullMode >= 2)
								// repeat next vertex to get culling right
								dupe_next_vtx = true;
						}
						break;
					}
					i++;
				}
			}
			else
			{
				last_good_vtx = poly->first + i;
				if (dupe_next_vtx)
				{
					ctx.idx.push_back(last_good_vtx);
					dupe_next_vtx = false;
				}
				ctx.idx.push_back(last_good_vtx);
			}
		}
		if (last_poly == poly)
		{
			poly->first = first_index;
			poly->count = ctx.idx.size() - first_index;
		}
		else
		{
			last_poly->count = ctx.idx.size() - last_poly->first;
			poly->count = 0;
		}
	}
}

//
// Create the vertex index, eliminating invalid vertices and merging strips when possible.
// Use degenerate triangles to link strips.
//
void makeIndex(std::vector<PolyParam>& polys, int first, int end, bool merge, rend_context& ctx)
{
	if (first >= (int)polys.size())
		return;
	PolyParam *last_poly = nullptr;
	const PolyParam *end_poly = polys.data() + end;
	bool cullingReversed = false;
	for (PolyParam *poly = &polys[first]; poly != end_poly; poly++)
	{
		int first_index;
		bool dupe_next_vtx = false;
		if (merge
				&& last_poly != nullptr
				&& last_poly->count != 0
				&& poly->equivalentIgnoreCullingDirection(*last_poly))
		{
			const u32 last_vtx = ctx.idx[last_poly->first + last_poly->count - 1];
			ctx.idx.push_back(last_vtx);
			if (poly->isp.CullMode < 2 || poly->isp.CullMode == last_poly->isp.CullMode)
			{
				if (cullingReversed)
					ctx.idx.push_back(last_vtx);
				cullingReversed = false;
			}
			else
			{
				if (!cullingReversed)
					ctx.idx.push_back(last_vtx);
				cullingReversed = true;
			}
			dupe_next_vtx = true;
			first_index = last_poly->first;
		}
		else
		{
			last_poly = poly;
			first_index = ctx.idx.size();
			cullingReversed = false;
		}
		int last_good_vtx = -1;
		for (u32 i = 0; i < poly->count; i++)
		{
			const Vertex& vtx = ctx.verts[poly->first + i];
			if (!poly->isNaomi2() && is_vertex_inf(vtx))
			{
				while (i < poly->count - 1)
				{
					const Vertex& next_vtx = ctx.verts[poly->first + i + 1];
					if (!is_vertex_inf(next_vtx))
					{
						// repeat last and next vertices to link strips
						if (last_good_vtx >= 0)
						{
							verify(!dupe_next_vtx);
							ctx.idx.push_back(last_good_vtx);
							dupe_next_vtx = true;
						}
						break;
					}
					i++;
				}
			}
			else
			{
				last_good_vtx = poly->first + i;
				if (dupe_next_vtx)
				{
					ctx.idx.push_back(last_good_vtx);
					dupe_next_vtx = false;
				}
				const u32 count = ctx.idx.size() - first_index;
				if (((i ^ count) & 1) ^ cullingReversed)
					ctx.idx.push_back(last_good_vtx);
				ctx.idx.push_back(last_good_vtx);
			}
		}
		if (last_poly == poly)
		{
			poly->first = first_index;
			poly->count = ctx.idx.size() - first_index;
		}
		else
		{
			last_poly->count = ctx.idx.size() - last_poly->first;
			poly->count = 0;
		}
	}
}


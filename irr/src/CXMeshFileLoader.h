// Copyright (C) 2002-2012 Nikolaus Gebhardt
// This file is part of the "Irrlicht Engine".
// For conditions of distribution and use, see copyright notice in irrlicht.h

#pragma once

#include "IMeshLoader.h"
#include "irrArray.h"
#include "irrString.h"
#include "irr_ptr.h"
#include "S3DVertex.h"
#include "SMaterial.h"
#include "SkinnedMesh.h"

#include <array>
#include <memory> // std::unique_ptr
#include <string>

namespace scene
{
class ISceneManager;


class CXMeshReader
{
public:
	IAnimatedMesh *createMesh(io::IReadFile *file);

private:
	struct SXMesh
	{
		SXMesh();
		~SXMesh();

		// this mesh contains triangulated texture data.
		// because in an .x file, faces can be made of more than 3
		// vertices, the indices data structure is triangulated during the
		// loading process. The IndexCountPerFace array is filled during
		// this triangulation process and stores how much indices belong to
		// every face. This data structure can be ignored, because all data
		// in this structure is triangulated.

		core::stringc Name;

		u32 MaxSkinWeightsPerVertex = 0;
		u32 MaxSkinWeightsPerFace = 0;
		u32 BoneCount = 0;

		/// Count of indices and materials (optional) per face (similar to OpenGL Primitives).
		/// See Direct3D9 documentation on 'template MeshFace' and 'template Mesh'.
		/// Value is often 3 (-> triangle), but can be more (-> polygon).
		core::array<u16> IndexCountPerFace;

		/// One buffer for each `video::SMaterial` in `Materials`
		std::vector<irr_ptr<scene::SSkinMeshBuffer>> Buffers;

		core::array<video::S3DVertex> Vertices;
		core::array<core::vector2df> TCoords2;

		/// Triplets (batches of 3) indices for each triangle, index in `Vertices`.
		core::array<u32> Indices;

		/// Index for `Materials` for each triangle. Size: `Indices.size() / 3`
		core::array<u32> FaceMaterialIndices;

		core::array<video::SMaterial> Materials; // material array

		struct Weight {
			u16 joint_id;
			u32 global_vertex_id;
			f32 strength;
		};
		std::vector<Weight> Weights;

		s32 AttachedJointID = -1;

		bool HasSkinning = false;
		bool HasVertexColors = false;
	};

	bool load(io::IReadFile *file);

	bool readFileIntoMemory(io::IReadFile *file);

	bool parseFile();

	bool parseDataObject();

	bool parseDataObjectTemplate();

	bool parseDataObjectFrame(SkinnedMesh::SJoint *parent);

	bool parseDataObjectTransformationMatrix(core::matrix4 &mat);

	bool parseDataObjectMesh(SXMesh &mesh);

	bool parseDataObjectSkinWeights(SXMesh &mesh);

	bool parseDataObjectSkinMeshHeader(SXMesh &mesh);

	bool parseDataObjectMeshNormals(SXMesh &mesh);

	bool parseDataObjectMeshTextureCoords(SXMesh &mesh);

	bool parseDataObjectMeshVertexColors(SXMesh &mesh);

	bool parseDataObjectMeshMaterialList(SXMesh &mesh);

	bool parseDataObjectAnimationSet();

	bool parseDataObjectAnimationTicksPerSecond();

	bool parseDataObjectAnimation();

	bool parseDataObjectAnimationKey(SkinnedMesh::Keys &keys);

	bool parseDataObjectTextureFilename(core::stringc &texturename);

	bool parseUnknownDataObject();

	//! places pointer to next begin of a token, and ignores comments
	void findNextNoneWhiteSpace();

	//! places pointer to next begin of a token, which must be a number,
	// and ignores comments
	void findNextNoneWhiteSpaceNumber();

	//! returns next parseable token. Returns empty string if no token there
	core::stringc getNextToken();

	//! reads header of dataobject including the opening brace.
	//! returns false if error happened, and writes name of object
	//! if there is one
	bool readHeadOfDataObject(core::stringc *outname = 0);

	//! checks for closing curly brace, returns false if not there
	bool checkForClosingBrace();

	//! checks for one following semicolons, returns false if not there
	bool checkForOneFollowingSemicolons();

	//! checks for two following semicolons, returns false if they are not there
	bool checkForTwoFollowingSemicolons();

	/// Returns `true` if `datasize` matches `chunksize * VertexCount`.
	bool checkDataSizeByVertices(const SXMesh &mesh, const core::stringc &objectName,
			u32 datasize, u16 chunksize) const;

	//! reads a x file style string
	bool getNextTokenAsString(core::stringc &out);

	void readUntilEndOfLine();

	size_t remainingBytes() { return End - P; }

	// Incrementing P past End is UB, so don't do that.
	void advance(size_t n) { P += std::min(n, remainingBytes()); }

	// P == End should suffice, but P >= End is more robust.
	bool eof() { return P >= End; }

	template<size_t N>
	std::array<u8, N> readBytes()
	{
		std::array<u8, N> res{}; // zeroed
		size_t got = std::min(N, remainingBytes());
		std::memcpy(res.data(), P, got);
		P += got;
		return res;
	}

	template<typename T>
	T readBinNum()
	{
		const auto bytes = readBytes<sizeof(T)>();
		T res;
		std::memcpy(&res, bytes.data(), sizeof(T));
#ifdef __BIG_ENDIAN__
		res = os::Byteswap::byteswap(res);
#endif
		return res;
	}

	/// Read a binary-encoded string (u32 length followed by characters)
	core::stringc readBinString();

	u32 readInt();

	f32 readFloat();

	bool readVector2(core::vector2df &vec);

	bool readVector3(core::vector3df &vec);

	bool readMatrix(core::matrix4 &mat);

	bool readRGB(video::SColor &color);

	bool readRGBA(video::SColor &color);

	SkinnedMesh::SJoint *addJoint(SkinnedMesh::SJoint *parent, std::string name);
	void addKeys(u16 joint_id, SkinnedMesh::Keys &&keys);

	SkinnedMeshBuilder AnimatedMesh;
	/// Mapping from joint ID to index in joint keys
	std::vector<std::optional<u16>> JointKeysIdx;

	std::vector<c8> Buffer;
	const c8 *P = nullptr;
	const c8 *End = nullptr;
	// counter for number arrays in binary format
	u32 BinaryNumCount = 0;
	u32 Line = 0;

	bool ErrorState = false;

	std::vector<std::unique_ptr<SXMesh>> Meshes;

	u32 MajorVersion = 0;
	u32 MinorVersion = 0;
	bool BinaryFormat = false;
	c8 FloatSize = 0;
};


//! Meshloader capable of loading .x meshes.
//! See https://learn.microsoft.com/en-us/windows/win32/direct3d9/dx9-graphics-reference-x-file-format
//! ... and also https://paulbourke.net/dataformats/directx/
class CXMeshFileLoader : public IMeshLoader
{
public:
	//! Constructor
	CXMeshFileLoader(scene::ISceneManager *smgr);

	//! returns true if the file maybe is able to be loaded by this class
	//! based on the file extension (e.g. ".cob")
	bool isALoadableFileExtension(const io::path &filename) const override;

	//! creates/loads an animated mesh from the file.
	//! \return Pointer to the created mesh. Returns 0 if loading failed.
	//! If you no longer need the mesh, you should call IAnimatedMesh::drop().
	//! See IReferenceCounted::drop() for more information.
	IAnimatedMesh *createMesh(io::IReadFile *file) override;
};

} // end namespace scene

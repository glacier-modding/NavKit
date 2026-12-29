import ctypes
import enum
import io
import json
import math
import os
import re
import struct
import sys
import urllib.parse
from timeit import default_timer as timer

import contextlib
import copy
import logging
import subprocess
import threading

import numpy as np

# Blender's modules. Without them, as in the workers that convert PRIMs in Blender's own Python, only the PRIM and
# ALOC readers and writers work.
try:
    import bmesh
    import bpy
    import mathutils
    from bpy.types import (
        Context,
    )
except ImportError:
    bmesh = bpy = mathutils = Context = None

glacier2glb_enabled_log_levels = ["ERROR", "WARNING", "INFO"]  # Log levels are "TRACE", "DEBUG", "INFO", "WARNING", "ERROR"
glb_logger = logging.getLogger("gltf2")
glb_logger.setLevel(logging.ERROR)
glb_logger.disabled = True

# General


def log(level: str, msg: str, filter_field: str):
    if level in glacier2glb_enabled_log_levels:  # and filter_field == "007573591BE1BE69":
        # print("[" + str(level) + "] " + str(filter_field) + ": " + str(msg), flush=True)
        if level != "INFO":
            print("[" + str(level) + "] " + str(filter_field) + ": " + str(msg), flush=True)
        else:
            print(str(msg), flush=True)
        try:
            sys.stdout.flush()
            os.fsync(sys.stdout.fileno())
        except OSError:
            pass


class BinaryReader:
    def __init__(self, stream):
        self.file = stream

    def close(self):
        self.file.close()

    def seek(self, position):
        self.file.seek(position)

    def seekBy(self, value):
        self.file.seek(self.file.tell() + value)

    def tell(self):
        return self.file.tell()

    # reading
    def readHex(self, length):
        hexdata = self.file.read(length)
        hexstr = ""
        for h in hexdata:
            hexstr = hex(h)[2:].zfill(2) + hexstr
        return hexstr

    def readInt64(self):
        return struct.unpack("q", self.file.read(8))[0]

    def readIntBigEndian(self):
        return struct.unpack(">i", self.file.read(4))[0]

    def readUInt64(self):
        return struct.unpack("Q", self.file.read(8))[0]

    def readInt(self):
        return struct.unpack("i", self.file.read(4))[0]

    def readUInt(self):
        return struct.unpack("I", self.file.read(4))[0]

    def readUShort(self):
        return struct.unpack("H", self.file.read(2))[0]

    def readShort(self):
        return struct.unpack("h", self.file.read(2))[0]

    def readByte(self):
        return struct.unpack("b", self.file.read(1))[0]

    def readUByte(self):
        return struct.unpack("B", self.file.read(1))[0]

    def readFloat(self):
        return struct.unpack("!f", bytes.fromhex(self.readHex(4)))[0]

    def readShortVec(self, size):
        vec = [0] * size
        for i in range(size):
            vec[i] = self.readShort()
        return vec

    def readShortQuantizedVec(self, size):
        vec = [0] * size
        for i in range(size):
            vec[i] = self.readShort() / 0x7FFF
        return vec

    def readShortQuantizedVecScaledBiased(self, size, scale, bias):
        vec = [0] * size
        for i in range(size):
            vec[i] = ((self.readShort() * scale[i]) / 0x7FFF) + bias[i]
        return vec

    def readUByteQuantizedVec(self, size):
        vec = [0] * size
        for i in range(size):
            vec[i] = ((self.readUByte() * 2) / 255) - 1
        return vec

    def readUByteVec(self, size):
        vec = [0] * size
        for i in range(size):
            vec[i] = self.readUByte()
        return vec

    def readUShortToFloatVec(self, size):
        vec = [0] * size
        for i in range(size):
            vec[i] = ((self.readUShort() * float(2.0)) / float(65535.0)) - float(1.0)
        return vec

    def readFloatVec(self, size):
        vec = [0] * size
        for i in range(size):
            vec[i] = self.readFloat()
        return vec

    def readUBytesToBitBoolArray(self, size):
        bit_array = ""
        bool_array = []
        bytes = self.readUByteVec(size)
        for i in range(size):
            bit_array = bin(bytes[i])[2:].zfill(8) + bit_array
        for i in bit_array[::-1]:
            bool_array.append(True if i == "1" else False)
        return {"count": sum(bool_array), "bones": bool_array}

    def readUIntVec(self, size):
        vec = [0] * size
        for i in range(size):
            vec[i] = self.readUInt()
        return vec

    def readIntVec(self, size):
        vec = [0] * size
        for i in range(size):
            vec[i] = self.readInt()
        return vec

    def readString(self, length):
        string = []
        for char in range(length):
            c = self.file.read(1)
            if c != b"\x00":
                string.append(c)
        return b"".join(string)

    def readCString(self):
        string = []
        while True:
            c = self.file.read(1)
            if c == b"\x00":
                return b"".join(string)
            string.append(c)

    # writing
    def align(self, num, bit=0x0):
        padding = (num - (self.tell() % num)) % num
        self.writeHex(bytes([bit] * padding))

    def writeHex(self, bytes):
        self.file.write(bytes)

    def writeInt64(self, val):
        self.file.write(val.to_bytes(8, byteorder="little", signed=True))

    def writeUInt64(self, val):
        self.file.write(val.to_bytes(8, byteorder="little", signed=False))

    def writeInt(self, val):
        self.file.write(val.to_bytes(4, byteorder="little", signed=True))

    def writeUInt(self, val):
        self.file.write(val.to_bytes(4, byteorder="little", signed=False))

    def writeShort(self, val):
        self.file.write(val.to_bytes(2, byteorder="little", signed=True))

    def writeUShort(self, val):
        self.file.write(val.to_bytes(2, byteorder="little", signed=False))

    def writeByte(self, val):
        self.file.write(val.to_bytes(1, byteorder="little", signed=True))

    def writeUByte(self, val):
        self.file.write(val.to_bytes(1, byteorder="little", signed=False))

    def writeFloat(self, val):
        self.file.write(struct.pack("f", val))

    def writeShortVec(self, vec):
        for val in vec:
            self.writeShort(val)

    def writeShortQuantizedVec(self, vec):
        for i in range(len(vec)):
            self.writeShort(int(round(vec[i] * 0x7FFF)))

    def writeShortQuantizedVecScaledBiased(self, vec, scale, bias):
        for i in range(len(vec)):
            value = int(round(((vec[i] - bias[i]) * 0x7FFF) / scale[i]))
            if value > 0x7FFF:
                value = 0x7FFF
            elif value < -0x7FFF:
                value = -0x7FFF
            self.writeShort(value)

    def writeUByteQuantizedVec(self, vec):
        for val in vec:
            self.writeUByte(int(round(((val + 1) * 255) / 2)))

    def writeUByteVec(self, vec):
        for val in vec:
            self.writeUByte(val)

    def writeUShortFromFloatVec(self, vec):
        for val in vec:
            self.writeUShort(int(round(((val + 1) * 0xFFFF) / 2)))

    def writeFloatVec(self, vec):
        for val in vec:
            self.writeFloat(val)

    def writeUBytesFromBitBoolArray(self, vec):
        log("ERROR",
            "Attempted to use writeUBytesFromBitBoolArray, but this function is not implemented yet!",
            "writeUBytesFromBitBoolArray"
            )

    def writeUIntVec(self, vec):
        for val in vec:
            self.writeUInt(val)

    def writeIntVec(self, vec):
        for val in vec:
            self.writeInt(val)

    def writeCString(self, string):
        if len(string) > 0:
            self.writeHex(string)
            self.writeUByte(0)

    def writeString(self, string, length):
        self.writeHex(string)
        self.writeUByteVec([0] * (length - len(string)))

    def IOI_round(self, float):
        # please upgrade to a modulo solution
        byte_const = 1 / 255
        rounded_byte = 0
        byte = int(float / byte_const)
        if abs(float - (byte * byte_const)) > abs(float - ((byte + 1) * byte_const)):
            rounded_byte = byte
        else:
            rounded_byte = byte + 1

        return rounded_byte - 1


# PRIM

"""
The RenderPrimitive format:

RenderPrimitive ↴
    PrimObjectHeader
    Objects ↴
        PrimMesh ↴
            PrimObject
            PrimSubMesh ↴
                PrimObject
        ...
"""


class PhysicsDataType(enum.IntEnum):
    NONE = 0
    CONVEX_MESH = 1
    TRIANGLE_MESH = 2
    CONVEX_MESH_AND_TRIANGLE_MESH = 3
    PRIMITIVE = 4
    CONVEX_MESH_AND_PRIMITIVE = 5
    TRIANGLE_MESH_AND_PRIMITIVE = 6
    UNKNOWN_129 = 129
    UNKNOWN_130 = 130
    KINEMATIC_LINKED = 132
    SHATTER_LINKED = 144
    KINEMATIC_LINKED_2 = 192


class PhysicsCollisionType(enum.IntEnum):
    NONE = 0
    STATIC = 1
    RIGIDBODY = 2
    SHATTER_LINKED = 16
    KINEMATIC_LINKED = 32
    BACKWARD_COMPATIBLE = 2147483647


class PrimObjectSubtype(enum.IntEnum):
    """
    Enum defining a subtype. All objects inside a prim have a subtype
    The StandarduvX types are not used within the H2016, H2 and H3 games,
    a probable cause for this is the introduction of a num_uvchannels variable.
    """

    Standard = 0
    Linked = 1
    Weighted = 2
    Standarduv2 = 3
    Standarduv3 = 4
    Standarduv4 = 5


class PrimType(enum.IntEnum):
    """
    A type property attached to all headers found within the prim format
    """

    Unknown = 0
    ObjectHeader = 1
    Mesh = 2
    Decal = 3
    Sprites = 4
    Shape = 5
    Unused = 6


class PrimMeshClothId:
    """Bitfield defining properties of the cloth data. Most bits are unknown."""

    def __init__(self, value):
        self.bitfield = value

    def isSmoll(self):  # thank PawRep for this amazing name :)
        return self.bitfield & 0x80 == 0x80

    def isCage(self):
        """Whether the mesh is a cage that the cloth is simulated with, which the game doesn't draw."""
        return self.isSmoll()

    def write(self, br):
        br.writeUInt(self.bitfield)


class PrimObjectHeaderPropertyFlags:
    """Global properties defined in the main header of a RenderPrimitive."""

    def __init__(self, val: int):
        self.bitfield = val

    def hasBones(self):
        return self.bitfield & 0b1 == 1

    def hasFrames(self):
        return self.bitfield & 0b10 == 2

    def isLinkedObject(self):
        return self.bitfield & 0b100 == 4

    def isWeightedObject(self):
        return self.bitfield & 0b1000 == 8

    def useBounds(self):
        return self.bitfield & 0b100000000 == 128

    def hasHighResolution(self):
        return self.bitfield & 0b1000000000 == 256

    def write(self, br):
        br.writeUInt(self.bitfield)

    def toString(self):
        return (
                "Object Header property flags:\n"
                + "\thas bones:\t\t"
                + str(self.hasBones())
                + "\n"
                + "\thas frames:\t\t"
                + str(self.hasFrames())
                + "\n"
                + "\tis linked object:\t"
                + str(self.isLinkedObject())
                + "\n"
                + "\tis weighted object:\t"
                + str(self.isWeightedObject())
                + "\n"
                + "\tuse bounds:\t\t"
                + str(self.useBounds())
                + "\n"
                + "\thas high resolution:\t"
                + str(self.hasHighResolution())
                + "\n"
        )


class PrimObjectPropertyFlags:
    """Mesh specific properties, used in Mesh and SubMesh."""

    def __init__(self, value: int):
        self.bitfield = value

    def isXaxisLocked(self):
        return self.bitfield & 0b1 == 1

    def isYaxisLocked(self):
        return self.bitfield & 0b10 == 2

    def isZaxisLocked(self):
        return self.bitfield & 0b100 == 4

    def isHighResolution(self):
        return self.bitfield & 0b1000 == 8

    def hasPs3Edge(self):
        return self.bitfield & 0b10000 == 16

    def useColor1(self):
        return self.bitfield & 0b100000 == 32

    def hasNoPhysicsProp(self):
        return self.bitfield & 0b1000000 == 64

    def setXaxisLocked(self):
        self.bitfield |= 0b1

    def setYaxisLocked(self):
        self.bitfield |= 0b10

    def setZaxisLocked(self):
        self.bitfield |= 0b100

    def setHighResolution(self):
        self.bitfield |= 0b1000

    def setColor1(self):
        self.bitfield |= 0b100000

    def setNoPhysics(self):
        self.bitfield |= 0b1000000

    def write(self, br):
        br.writeUByte(self.bitfield)

    def toString(self):
        return (
                "Object property flags:\n"
                + "\tX axis locked:\t\t"
                + str(self.isXaxisLocked())
                + "\n"
                + "\tY axis locked:\t\t"
                + str(self.isYaxisLocked())
                + "\n"
                + "\tZ axis locked:\t\t"
                + str(self.isZaxisLocked())
                + "\n"
                + "\tis high resolution:\t"
                + str(self.isHighResolution())
                + "\n"
                + "\thas ps3 edge:\t\t"
                + str(self.hasPs3Edge())
                + "\n"
                + "\tuses color1:\t\t"
                + str(self.useColor1())
                + "\n"
                + "\thas no physics props:\t"
                + str(self.hasNoPhysicsProp())
                + "\n"
        )


class BoxColiEntry:
    """Helper class for BoxColi, defines an entry to store BoxColi"""

    def __init__(self):
        self.min = [0] * 3
        self.max = [0] * 3

    def read(self, br):
        self.min = br.readUByteVec(3)
        self.max = br.readUByteVec(3)

    def write(self, br):
        br.writeUByteVec(self.min)
        br.writeUByteVec(self.max)


class BoxColi:
    """Used to store and array of BoxColi. Used for bullet collision"""

    def __init__(self):
        self.tri_per_chunk = 0x20
        self.box_entries = []

    def read(self, br):
        num_chunks = br.readUShort()
        self.tri_per_chunk = br.readUShort()
        self.box_entries = [-1] * num_chunks
        self.box_entries = [BoxColiEntry() for _ in range(num_chunks)]
        for box_entry in self.box_entries:
            box_entry.read(br)

    def write(self, br):
        br.writeUShort(len(self.box_entries))
        br.writeUShort(self.tri_per_chunk)
        for entry in self.box_entries:
            entry.write(br)
        br.align(4)


class Vertex:
    """A vertex with all field found inside a RenderPrimitive file"""

    def __init__(self):
        self.position = [0] * 4
        self.weight = [[0] * 4 for _ in range(2)]
        self.joint = [[0] * 4 for _ in range(2)]
        self.normal = [1] * 4
        self.tangent = [1] * 4
        self.bitangent = [1] * 4
        self.uv = [[0] * 2]
        self.color = [0xFF] * 4


class PrimMesh:
    """A subMesh wrapper class, used to store information about a mesh, as well as the mesh itself (called sub_mesh)"""

    def __init__(self):
        self.prim_object = PrimObject(2)
        self.pos_scale = [
                             1.0
                         ] * 4  # TODO: Remove this, should be calculated when exporting
        self.pos_bias = [0.0] * 4  # TODO: No need to keep these around
        self.tex_scale_bias = [1.0, 1.0, 0.0, 0.0]  # TODO: This can also go
        self.cloth_id = PrimMeshClothId(0)
        self.sub_mesh = PrimSubMesh()

    def read_knt(self, br, flags):
        """Reads an object of a 007 First Light PRIM. Its record, 128 bytes, holds the PrimObject (with the LOD mask
        and property bytes swapped), then what HITMAN 3 keeps in the sub mesh's own record (vertex and index counts and
        offsets, collision and cloth offsets, and a field that is always 0xFFFFFFFF), then the position scale and bias
        and UV scale and bias, then 4 bytes of which the third is the number of UV channels."""
        self.prim_object.read(br, lod_mask_first=True)
        num_vertices = br.readUInt()
        vertices_offset = br.readUInt()
        num_indices = br.readUInt()
        num_additional_indices = br.readUInt()
        indices_offset = br.readUInt()
        collision_offset = br.readUInt()
        br.readUInt()  # cloth offset
        br.readUInt()  # 0xFFFFFFFF
        self.pos_scale = br.readFloatVec(4)
        self.pos_bias = br.readFloatVec(4)
        self.tex_scale_bias = br.readFloatVec(4)
        num_uvchannels = br.readUByteVec(4)[2]
        old_offset = br.tell()
        self.sub_mesh.read_knt(br, self, flags, num_vertices, vertices_offset, num_indices, num_additional_indices,
                               indices_offset, collision_offset, num_uvchannels)
        if flags.isWeightedObject():
            # A weighted mesh's record goes on with the offsets of its bone tables, of a block of unknown meaning, and
            # of the bones and weights of its vertices.
            br.seek(old_offset + 16)
            br.seek(br.readUInt())
            self.sub_mesh.vertexBuffer.read_knt_skin(br)
        br.seek(old_offset)

    def read(self, br, flags):
        self.prim_object.read(br)

        # this will point to a table of submeshes, this is not really usefull since this table will always contain a
        # single pointer if the table were to contain multiple pointer we'd have no way of knowing since the table
        # size is never defined. to improve readability sub_mesh_table is not an array
        sub_mesh_table_offset = br.readUInt()

        self.pos_scale = br.readFloatVec(4)
        self.pos_bias = br.readFloatVec(4)
        self.tex_scale_bias = br.readFloatVec(4)

        self.cloth_id = PrimMeshClothId(br.readUInt())

        old_offset = br.tell()
        br.seek(sub_mesh_table_offset)
        sub_mesh_offset = br.readUInt()
        br.seek(sub_mesh_offset)
        self.sub_mesh.read(br, self, flags)
        br.seek(
            old_offset
        )  # reset offset to end of header, this is required for WeightedPrimMesh

    def write(self, br, flags):
        self.update()

        sub_mesh_offset = self.sub_mesh.write(br, self, flags)

        header_offset = br.tell()

        self.prim_object.write(br)

        br.writeUInt(sub_mesh_offset)

        br.writeFloatVec(self.pos_scale)
        br.writeFloatVec(self.pos_bias)
        br.writeFloatVec(self.tex_scale_bias)

        self.cloth_id.write(br)

        br.align(16)

        return header_offset

    def update(self):
        bb = self.sub_mesh.calc_bb()
        bb_min = bb[0]
        bb_max = bb[1]

        # set bounding box
        self.prim_object.min = bb_min
        self.prim_object.max = bb_max

        # set position scale
        self.pos_scale[0] = (bb_max[0] - bb_min[0]) * 0.5
        self.pos_scale[1] = (bb_max[1] - bb_min[1]) * 0.5
        self.pos_scale[2] = (bb_max[2] - bb_min[2]) * 0.5
        self.pos_scale[3] = 0.5
        for i in range(3):
            self.pos_scale[i] = 0.5 if self.pos_scale[i] <= 0.0 else self.pos_scale[i]

        # set position bias
        self.pos_bias[0] = (bb_max[0] + bb_min[0]) * 0.5
        self.pos_bias[1] = (bb_max[1] + bb_min[1]) * 0.5
        self.pos_bias[2] = (bb_max[2] + bb_min[2]) * 0.5
        # HITMAN 3's PRIMs quantize W, which is always 1, with a scale and bias of 0.5, so it is stored as the largest
        # short. With a bias of 1, as 007 First Light's have, it is stored as 0, and HITMAN 3 draws the mesh black.
        self.pos_bias[3] = 0.5

        bb_uv = self.sub_mesh.calc_UVbb()
        bb_uv_min = bb_uv[0]
        bb_uv_max = bb_uv[1]

        # set UV scale
        self.tex_scale_bias[0] = (bb_uv_max[0] - bb_uv_min[0]) * 0.5
        self.tex_scale_bias[1] = (bb_uv_max[1] - bb_uv_min[1]) * 0.5
        for i in range(2):
            self.tex_scale_bias[i] = (
                0.5 if self.tex_scale_bias[i] <= 0.0 else self.tex_scale_bias[i]
            )

        # set UV bias
        self.tex_scale_bias[2] = (bb_uv_max[0] + bb_uv_min[0]) * 0.5
        self.tex_scale_bias[3] = (bb_uv_max[1] + bb_uv_min[1]) * 0.5


# The bones that a weighted mesh of HITMAN 3 can have, whose indices are bytes with 255 for none.
HM3_MAX_BONES = 255


def write_shared(br, kind, write):
    """Writes a block of data with @p write once a file, as the game's files have it: meshes with the same block, such as
    the LODs of one, share it. Returns its offset. The writing of weighted meshes and bone rigs is from io_scene_glacier's
    file_prim/format.py and file_borg/format.py."""
    data = io.BytesIO()
    write(BinaryReader(data))
    if not hasattr(br, "shared_blocks"):
        br.shared_blocks = {}
    key = kind, data.getvalue()
    if key not in br.shared_blocks:
        br.shared_blocks[key] = br.tell()
        br.writeHex(data.getvalue())
    return br.shared_blocks[key]


class PrimMeshWeighted(PrimMesh):
    """A different variant of PrimMesh. In addition to PrimMesh it also stores bone data"""

    def __init__(self):
        super().__init__()
        self.num_copy_bones = 0
        self.copy_bones = 0
        self.bone_indices = BoneIndices()
        self.bone_info = BoneInfo()

    def read(self, br, flags):
        super().read(br, flags)
        self.num_copy_bones = br.readUInt()
        copy_bones_offset = br.readUInt()

        bone_indices_offset = br.readUInt()
        bone_info_offset = br.readUInt()

        br.seek(copy_bones_offset)
        self.copy_bones = 0  # empty, because unknown

        br.seek(bone_indices_offset)
        self.bone_indices.read(br)

        br.seek(bone_info_offset)
        self.bone_info.read(br)

    def write(self, br, flags):
        self.update()
        sub_mesh_offset = self.sub_mesh.write(br, self, flags)
        bone_info_offset = write_shared(br, "bone info", self.bone_info.write)
        bone_indices_offset = write_shared(br, "bone indices", self.bone_indices.write)

        header_offset = br.tell()
        self.prim_object.write(br)

        br.writeUInt(sub_mesh_offset)

        br.writeFloatVec(self.pos_scale)
        br.writeFloatVec(self.pos_bias)
        br.writeFloatVec(self.tex_scale_bias)

        self.cloth_id.write(br)

        br.writeUInt(self.num_copy_bones)
        br.writeUInt(0)  # copy_bones offset PLACEHOLDER

        br.writeUInt(bone_indices_offset)
        br.writeUInt(bone_info_offset)

        br.align(16)
        return header_offset

    def pack_weights(self):
        """Orders the bones of each vertex as the game does, heaviest first, with weights that are bytes adding up to
        255 and bone 0 where there is no weight."""
        for vertex in self.sub_mesh.vertexBuffer.vertices:
            pairs = zip(vertex.joint[0] + vertex.joint[1][:2], vertex.weight[0] + vertex.weight[1][:2])
            influences = sorted(((bone, weight) for bone, weight in pairs if weight > 0), key=lambda pair: -pair[1])
            influences = influences or [(0, 1.0)]
            total = sum(weight for _, weight in influences)
            exact = [weight * 255 / total for _, weight in influences]
            weights = [round(weight) for weight in exact]
            while sum(weights) != 255:
                # The one that rounding moved the most.
                step = 1 if sum(weights) < 255 else -1
                weights[max(range(len(exact)), key=lambda i: (exact[i] - weights[i]) * step)] += step
            slots = sorted(((bone, weight) for (bone, _), weight in zip(influences, weights) if weight > 0),
                           key=lambda slot: -slot[1])
            slots += [(0, 0)] * (6 - len(slots))
            vertex.joint = [[bone for bone, _ in slots[:4]], [bone for bone, _ in slots[4:]] + [0, 0]]
            vertex.weight = [[weight / 255 for _, weight in slots[:4]],
                             [weight / 255 for _, weight in slots[4:]] + [0, 0]]

    def build_bone_tables(self):
        """Builds the bone info and bone indices from the bones of the vertices, as the game's have them: every triangle
        is listed under the main bone of each of its vertices."""
        main_bones = [vertex.joint[0][0] for vertex in self.sub_mesh.vertexBuffer.vertices]
        highest = max(bone for vertex in self.sub_mesh.vertexBuffer.vertices for bone in vertex.joint[0] + vertex.joint[1])
        if highest >= HM3_MAX_BONES:
            raise ValueError("it uses bone %d, and a mesh of HITMAN 3 can have %d" % (highest, HM3_MAX_BONES))
        indices = self.sub_mesh.indices
        triangles_of = {}
        for start in range(0, len(indices) - 2, 3):
            triangle = indices[start:start + 3]
            for bone in {main_bones[vertex] for vertex in triangle}:
                triangles_of.setdefault(bone, []).extend(triangle)
        self.bone_info = BoneInfo()
        data = [0, 0]  # the count of all, in 32 bits
        for place, bone in enumerate(sorted(triangles_of)):
            self.bone_info.bone_remap[bone] = place
            # The accel entry has the whole count, of which these are the low 16 bits.
            data.append((len(triangles_of[bone]) + 1) & 0xFFFF)
            entry = BoneAccel()
            entry.offset = len(data)
            entry.num_indices = len(triangles_of[bone])
            self.bone_info.accel_entries.append(entry)
            data.extend(triangles_of[bone])
        data[0], data[1] = len(data) & 0xFFFF, len(data) >> 16
        self.bone_info.total_size = 260 + 8 * len(triangles_of)
        self.bone_indices.bone_indices = data


class VertexBuffer:
    """A helper class used to store and manage the vertices found inside a PrimSubMesh"""

    def __init__(self):
        self.vertices = []

    def read(
            self,
            br,
            num_vertices: int,
            num_uvchannels: int,
            mesh: PrimMesh,
            sub_mesh_color1: [],
            sub_mesh_flags: PrimObjectPropertyFlags,
            flags: PrimObjectHeaderPropertyFlags,
            is_knt=False,
    ):
        self.vertices = [Vertex() for _ in range(num_vertices)]

        for vertex in self.vertices:
            if mesh.prim_object.properties.isHighResolution():
                vertex.position[0] = (
                                             br.readFloat() * mesh.pos_scale[0]
                                     ) + mesh.pos_bias[0]
                vertex.position[1] = (
                                             br.readFloat() * mesh.pos_scale[1]
                                     ) + mesh.pos_bias[1]
                vertex.position[2] = (
                                             br.readFloat() * mesh.pos_scale[2]
                                     ) + mesh.pos_bias[2]
                vertex.position[3] = 1
            else:
                vertex.position = br.readShortQuantizedVecScaledBiased(
                    4, mesh.pos_scale, mesh.pos_bias
                )

        if is_knt and flags.isWeightedObject():
            # 007 First Light keeps the bones and weights in a block of their own, which read_knt_skin reads, and has 8
            # bytes a vertex of unknown meaning here. The w of a position is the vertex's fourth bone.
            for vertex in self.vertices:
                if not mesh.prim_object.properties.isHighResolution() and mesh.pos_scale[3] != 0:
                    vertex.joint[0][3] = round((vertex.position[3] - mesh.pos_bias[3]) / mesh.pos_scale[3] * 0x7FFF)
                vertex.position[3] = 1
            br.seek(br.tell() + 8 * num_vertices)
        elif flags.isWeightedObject():
            for vertex in self.vertices:
                vertex.weight[0][0] = br.readUByte() / 255
                vertex.weight[0][1] = br.readUByte() / 255
                vertex.weight[0][2] = br.readUByte() / 255
                vertex.weight[0][3] = br.readUByte() / 255

                vertex.joint[0][0] = br.readUByte()
                vertex.joint[0][1] = br.readUByte()
                vertex.joint[0][2] = br.readUByte()
                vertex.joint[0][3] = br.readUByte()

                vertex.weight[1][0] = br.readUByte() / 255
                vertex.weight[1][1] = br.readUByte() / 255
                vertex.weight[1][2] = 0
                vertex.weight[1][3] = 0

                vertex.joint[1][0] = br.readUByte()
                vertex.joint[1][1] = br.readUByte()
                vertex.joint[1][2] = 0
                vertex.joint[1][3] = 0

        for vertex in self.vertices:
            vertex.normal = br.readUByteQuantizedVec(4)
            vertex.tangent = br.readUByteQuantizedVec(4)
            vertex.bitangent = br.readUByteQuantizedVec(4)
            vertex.uv = [0] * num_uvchannels
            for uv in range(num_uvchannels):
                vertex.uv[uv] = br.readShortQuantizedVecScaledBiased(
                    2, mesh.tex_scale_bias[0:2], mesh.tex_scale_bias[2:4]
                )

        # Weighted vertices always have a colour. 007 First Light's meshes that use color1 have one too when they also
        # have property bit 0x80 (kept in sync with io_scene_glacier's file_prim/format.py has_vertex_colors).
        has_vertex_colors = not mesh.prim_object.properties.useColor1() or flags.isWeightedObject()
        knt_colors = is_knt and (mesh.prim_object.properties.bitfield | sub_mesh_flags.bitfield) & 0x80
        if knt_colors:
            has_vertex_colors = True
        if has_vertex_colors:
            if not sub_mesh_flags.useColor1() or flags.isWeightedObject() or knt_colors:
                for vertex in self.vertices:
                    vertex.color = br.readUByteVec(4)
            else:
                for vertex in self.vertices:
                    vertex.color[0] = sub_mesh_color1[0]
                    vertex.color[1] = sub_mesh_color1[1]
                    vertex.color[2] = sub_mesh_color1[2]
                    vertex.color[3] = sub_mesh_color1[3]

    def read_knt_skin(self, br):
        """The bones of 007 First Light's weighted vertices: four weight bytes, and three 10 bit bones, the fourth being
        in the position."""
        for vertex in self.vertices:
            vertex.weight = [[weight / 255 for weight in br.readUByteVec(4)], [0] * 4]
            bones = br.readUInt()
            vertex.joint = [[bones & 0x3FF, bones >> 10 & 0x3FF, bones >> 20 & 0x3FF, vertex.joint[0][3]], [0] * 4]

    def write(
            self,
            br,
            mesh,
            sub_mesh_flags: PrimObjectPropertyFlags,
            flags: PrimObjectHeaderPropertyFlags,
    ):
        if len(self.vertices) > 0:
            num_uvchannels = len(self.vertices[0].uv)
        else:
            num_uvchannels = 0
        # positions
        for vertex in self.vertices:
            if mesh.prim_object.properties.isHighResolution():
                br.writeFloat(
                    (vertex.position[0] - mesh.pos_bias[0]) / mesh.pos_scale[0]
                )
                br.writeFloat(
                    (vertex.position[1] - mesh.pos_bias[1]) / mesh.pos_scale[1]
                )
                br.writeFloat(
                    (vertex.position[2] - mesh.pos_bias[2]) / mesh.pos_scale[2]
                )
            else:
                br.writeShortQuantizedVecScaledBiased(
                    vertex.position, mesh.pos_scale, mesh.pos_bias
                )

        # joints and weights
        if flags.isWeightedObject():
            for vertex in self.vertices:
                br.writeUByte(br.IOI_round(vertex.weight[0][0]))
                br.writeUByte(br.IOI_round(vertex.weight[0][1]))
                br.writeUByte(br.IOI_round(vertex.weight[0][2]))
                br.writeUByte(br.IOI_round(vertex.weight[0][3]))

                br.writeUByte(vertex.joint[0][0])
                br.writeUByte(vertex.joint[0][1])
                br.writeUByte(vertex.joint[0][2])
                br.writeUByte(vertex.joint[0][3])

                br.writeUByte(br.IOI_round(vertex.weight[1][0]))
                br.writeUByte(br.IOI_round(vertex.weight[1][1]))
                br.writeUByte(vertex.joint[1][0])
                br.writeUByte(vertex.joint[1][1])

        # ntb + uv
        for vertex in self.vertices:
            br.writeUByteQuantizedVec(vertex.normal)
            br.writeUByteQuantizedVec(vertex.tangent)
            br.writeUByteQuantizedVec(vertex.bitangent)
            for uv in range(num_uvchannels):
                br.writeShortQuantizedVecScaledBiased(
                    vertex.uv[uv], mesh.tex_scale_bias[0:2], mesh.tex_scale_bias[2:4]
                )

        # color
        if not mesh.prim_object.properties.useColor1() or flags.isWeightedObject():
            if not sub_mesh_flags.useColor1() or flags.isWeightedObject():
                for vertex in self.vertices:
                    br.writeUByteVec(vertex.color)


class PrimSubMesh:
    """Stores the mesh data. as well as the BoxColi and ClothData"""

    def __init__(self):
        self.prim_object = PrimObject(0)
        self.num_vertices = 0
        self.num_indices = 0
        self.num_additional_indices = 0
        self.num_uvchannels = 1
        self.dummy1 = bytes([0, 0, 0])
        self.vertexBuffer = VertexBuffer()
        self.indices = [0] * 0
        self.collision = BoxColi()
        self.cloth = -1

    def read_knt(self, br, mesh: PrimMesh, flags: PrimObjectHeaderPropertyFlags, num_vertices, vertices_offset,
                 num_indices, num_additional_indices, indices_offset, collision_offset, num_uvchannels):
        """Reads the mesh of a 007 First Light PRIM object, whose record @p mesh has read."""
        # The record holds one object header for the mesh and its sub mesh. The sub mesh gets its own copy, as writing
        # it as HITMAN 3's clears its LOD mask, which the mesh keeps.
        self.prim_object = copy.copy(mesh.prim_object)
        self.num_uvchannels = num_uvchannels
        br.seek(vertices_offset)
        self.vertexBuffer.read(br, num_vertices, num_uvchannels, mesh, self.prim_object.color1,
                               self.prim_object.properties, flags, is_knt=True)
        br.seek(indices_offset)
        self.indices = [br.readUShort() for _ in range(num_indices + num_additional_indices)]
        if self.prim_object.sub_type == PrimObjectSubtype.Linked:
            # The w of a linked vertex's position is its bone, and the mesh's collision is a table of boxes by bone.
            for vertex in self.vertexBuffer.vertices:
                vertex.joint[0][0] = round(vertex.position[3])
                vertex.position[3] = 1
        else:
            br.seek(collision_offset)
            self.collision.read(br)
        self.cloth = -1

    def read(self, br, mesh: PrimMesh, flags: PrimObjectHeaderPropertyFlags):
        self.prim_object.read(br)

        num_vertices = br.readUInt()
        vertices_offset = br.readUInt()
        num_indices = br.readUInt()
        num_additional_indices = br.readUInt()
        indices_offset = br.readUInt()
        collision_offset = br.readUInt()
        cloth_offset = br.readUInt()
        num_uvchannels = br.readUInt()

        # detour for vertices
        br.seek(vertices_offset)
        self.vertexBuffer.read(
            br,
            num_vertices,
            num_uvchannels,
            mesh,
            self.prim_object.color1,
            self.prim_object.properties,
            flags,
        )

        # detour for indices
        br.seek(indices_offset)
        self.indices = [-1] * (num_indices + num_additional_indices)
        for index in range(num_indices + num_additional_indices):
            self.indices[index] = br.readUShort()

        # detour for collision info
        br.seek(collision_offset)
        self.collision.read(br)

        # optional detour for cloth data,
        # !locked because the format is not known enough!
        if cloth_offset != 0 and self.cloth != -1:
            br.seek(cloth_offset)
            self.cloth.read(br, mesh, self)
        else:
            self.cloth = -1

    def write(self, br, mesh, flags: PrimObjectHeaderPropertyFlags):
        index_offset = br.tell()
        for index in self.indices:
            br.writeUShort(index)

        br.align(16)
        vert_offset = br.tell()
        self.vertexBuffer.write(br, mesh, self.prim_object.properties, flags)

        br.align(16)
        coll_offset = br.tell()
        self.collision.write(br)

        br.align(16)

        if self.cloth != -1:
            cloth_offset = br.tell()
            self.cloth.write(br, mesh)
            br.align(16)
        else:
            cloth_offset = 0

        header_offset = br.tell()
        # IOI uses a cleared primMesh object. so let's clear it here as well
        self.prim_object.lodmask = 0x0
        self.prim_object.wire_color = 0x0

        # TODO: optimze this away
        bb = self.calc_bb()
        self.prim_object.min = bb[0]
        self.prim_object.max = bb[1]
        self.prim_object.write(br)

        num_vertices = len(self.vertexBuffer.vertices)
        br.writeUInt(num_vertices)
        br.writeUInt(vert_offset)
        br.writeUInt(len(self.indices))
        br.writeUInt(
            0
        )  # additional indices kept at 0, because we do not know their purpose
        br.writeUInt(index_offset)
        br.writeUInt(coll_offset)
        br.writeUInt(cloth_offset)

        if num_vertices > 0:
            num_uvchannels = len(self.vertexBuffer.vertices[0].uv)
        else:
            num_uvchannels = 0

        br.writeUInt(num_uvchannels)

        br.align(16)

        obj_table_offset = br.tell()
        br.writeUInt(header_offset)
        br.writeUInt(0)  # padding
        br.writeUInt64(0)  # padding
        return obj_table_offset

    def calc_bb(self):
        bb_max = [-sys.float_info.max] * 3
        bb_min = [sys.float_info.max] * 3
        for vert in self.vertexBuffer.vertices:
            for axis in range(3):
                if bb_max[axis] < vert.position[axis]:
                    bb_max[axis] = vert.position[axis]

                if bb_min[axis] > vert.position[axis]:
                    bb_min[axis] = vert.position[axis]
        return [bb_min, bb_max]

    def calc_UVbb(self):
        bb_max = [-sys.float_info.max] * 3
        bb_min = [sys.float_info.max] * 3
        layer = 0
        for vert in self.vertexBuffer.vertices:
            for axis in range(2):
                if bb_max[axis] < vert.uv[layer][axis]:
                    bb_max[axis] = vert.uv[layer][axis]

                if bb_min[axis] > vert.uv[layer][axis]:
                    bb_min[axis] = vert.uv[layer][axis]
        return [bb_min, bb_max]


class PrimObject:
    """A header class used to store information about PrimMesh and PrimSubMesh"""

    def __init__(self, type_preset: int):
        self.prims = Prims(type_preset)
        self.sub_type = PrimObjectSubtype(0)
        self.properties = PrimObjectPropertyFlags(0)
        self.lodmask = 0xFF
        self.variant_id = 0
        self.zbias = 0
        self.zoffset = 0
        self.material_id = 0
        self.wire_color = 0xFFFFFFFF
        self.color1 = [
                          0xFF
                      ] * 4  # global color used when useColor1 is set. only works inside PrimSubMesh
        self.min = [0] * 3
        self.max = [0] * 3

    def read(self, br, lod_mask_first=False):
        self.prims.read(br)
        self.sub_type = PrimObjectSubtype(br.readUByte())
        if lod_mask_first:
            # 007 First Light's order.
            self.lodmask = br.readUByte()
            self.properties = PrimObjectPropertyFlags(br.readUByte())
        else:
            self.properties = PrimObjectPropertyFlags(br.readUByte())
            self.lodmask = br.readUByte()
        self.variant_id = br.readUByte()
        self.zbias = br.readUByte()  # draws mesh in front of others
        self.zoffset = (
            br.readUByte()
        )  # will move the mesh towards the camera depending on the distance to it
        self.material_id = br.readUShort()
        self.wire_color = br.readUInt()

        # global color used when useColor1 is set. will only work when defined inside PrimSubMesh
        self.color1 = br.readUByteVec(4)

        self.min = br.readFloatVec(3)
        self.max = br.readFloatVec(3)

    def write(self, br):
        self.prims.write(br)
        br.writeUByte(self.sub_type)
        self.properties.write(br)
        br.writeUByte(self.lodmask)
        br.writeUByte(self.variant_id)
        br.writeUByte(self.zbias)
        br.writeUByte(self.zoffset)
        br.writeUShort(self.material_id)
        br.writeUInt(self.wire_color)
        br.writeUByteVec(self.color1)

        br.writeFloatVec(self.min)
        br.writeFloatVec(self.max)


class BoneAccel:
    def __init__(self):
        self.offset = 0
        self.num_indices = 0

    def read(self, br):
        self.offset = br.readUInt()
        self.num_indices = br.readUInt()

    def write(self, br):
        br.writeUInt(self.offset)
        br.writeUInt(self.num_indices)


class BoneInfo:
    def __init__(self):
        self.total_size = 0
        self.bone_remap = [0xFF] * 255
        self.pad = 0
        self.accel_entries = []

    def read(self, br):
        self.total_size = br.readUShort()
        num_accel_entries = br.readUShort()
        self.bone_remap = [0] * 255
        for i in range(255):
            self.bone_remap[i] = br.readUByte()
        self.pad = br.readUByte()

        self.accel_entries = [BoneAccel() for _ in range(num_accel_entries)]
        for accel_entry in self.accel_entries:
            accel_entry.read(br)

    def write(self, br):
        br.writeUShort(self.total_size)
        br.writeUShort(len(self.accel_entries))
        for i in range(255):
            br.writeUByte(self.bone_remap[i])
        br.writeUByte(self.pad)

        for entry in self.accel_entries:
            entry.write(br)

        br.align(16)


class BoneIndices:
    def __init__(self):
        self.bone_indices = []

    def read(self, br):
        num_indices = br.readUInt()
        self.bone_indices = [0] * num_indices
        br.seek(
            br.tell() - 4
        )  # aligns the data to match the offset defined in the BonAccel entries
        for i in range(num_indices):
            self.bone_indices[i] = br.readUShort()

    def write(self, br):
        for index in self.bone_indices:
            br.writeUShort(index)

        br.align(16)


# needs additional research
class ClothData:
    """Class to store data about cloth"""

    def __init__(self):
        self.size = 0
        self.cloth_data = [0] * self.size

    def read(self, br, mesh: PrimMesh, sub_mesh: PrimSubMesh):
        if mesh.cloth_id.isSmoll():
            self.size = br.readUInt()
        else:
            self.size = 0x14 * sub_mesh.num_vertices
        self.cloth_data = [0] * self.size
        for i in range(self.size):
            self.cloth_data[i] = br.readUByte()

    def write(self, br, mesh):
        if mesh.cloth_id.isSmoll():
            br.writeUInt(len(self.cloth_data))
        for b in self.cloth_data:
            br.writeUByte(b)


class PrimHeader:
    """Small header class used by other header classes"""

    def __init__(self, type_preset):
        self.draw_destination = 0
        self.pack_type = 0
        self.type = PrimType(type_preset)

    def read(self, br):
        self.draw_destination = br.readUByte()
        self.pack_type = br.readUByte()
        self.type = PrimType(br.readUShort())

    def write(self, br):
        br.writeUByte(self.draw_destination)
        br.writeUByte(self.pack_type)
        br.writeUShort(self.type)


class Prims:
    """
    Wrapper class for PrimHeader.
    I'm not quite sure why it exists, but here it is :)
    """

    def __init__(self, type_preset: int):
        self.prim_header = PrimHeader(type_preset)

    def read(self, br):
        self.prim_header.read(br)

    def write(self, br):
        self.prim_header.write(br)


def object_table_fits(num_objects, object_table_offset, header_offset):
    """Whether a PRIM header's object count and object table offset make sense: a table of 1 to 4096 aligned
    offsets that ends by the header."""
    return 0 < num_objects <= 4096 and object_table_offset % 4 == 0 and \
        object_table_offset + 4 * num_objects <= header_offset


class PrimObjectHeader:
    """Global RenderPrimitive header. used by all objects defined"""

    def __init__(self):
        self.prims = Prims(1)
        self.property_flags = PrimObjectHeaderPropertyFlags(0)
        self.bone_rig_resource_index = 0xFFFFFFFF
        self.min = [sys.float_info.max] * 3
        self.max = [-sys.float_info.max] * 3
        self.object_table = []

    def read(self, br):
        self.prims.read(br)
        header_offset = br.tell() - 4
        self.property_flags = PrimObjectHeaderPropertyFlags(br.readUInt())
        self.bone_rig_resource_index = br.readUInt()
        fields = [br.readUInt() for _ in range(3)]
        # 007 First Light's header has an offset before the object count, which HITMAN 3's lacks. The object table is
        # before the header, so only one of the two readings fits.
        self.is_knt = not object_table_fits(fields[0], fields[1], header_offset) and object_table_fits(
            fields[1], fields[2], header_offset)
        if self.is_knt:
            num_objects, object_table_offset = fields[1], fields[2]
        else:
            num_objects, object_table_offset = fields[0], fields[1]
            br.seek(br.tell() - 4)

        self.min = br.readFloatVec(3)
        self.max = br.readFloatVec(3)

        br.seek(object_table_offset)
        object_table_offsets = [-1] * num_objects
        for obj in range(num_objects):
            object_table_offsets[obj] = br.readInt()

        self.object_table = [-1] * num_objects
        for obj in range(num_objects):
            br.seek(object_table_offsets[obj])
            if self.is_knt:
                self.object_table[obj] = PrimMeshWeighted() if self.property_flags.isWeightedObject() else PrimMesh()
                self.object_table[obj].read_knt(br, self.property_flags)
            elif self.property_flags.isWeightedObject():
                self.object_table[obj] = PrimMeshWeighted()
                self.object_table[obj].read(br, self.property_flags)
            else:
                self.object_table[obj] = PrimMesh()
                self.object_table[obj].read(br, self.property_flags)

    def write(self, br):
        obj_offsets = []
        for obj in self.object_table:
            if obj is not None:
                obj_offsets.append(obj.write(br, self.property_flags))

                self.append_bb(obj.prim_object.min, obj.prim_object.max)

        obj_table_offset = br.tell()
        for offset in obj_offsets:
            br.writeUInt(offset)

        br.align(16)

        header_offset = br.tell()
        self.prims.write(br)
        self.property_flags.write(br)

        if self.bone_rig_resource_index < 0:
            br.writeUInt(0xFFFFFFFF)
        else:
            br.writeUInt(self.bone_rig_resource_index)

        br.writeUInt(len(obj_offsets))
        br.writeUInt(obj_table_offset)

        br.writeFloatVec(self.min)
        br.writeFloatVec(self.max)

        if br.tell() % 8 != 0:
            br.writeUInt(0)
        return header_offset

    def append_bb(self, bb_min: [], bb_max: []):
        for axis in range(3):
            if bb_min[axis] < self.min[axis]:
                self.min[axis] = bb_min[axis]
            if bb_max[axis] > self.max[axis]:
                self.max[axis] = bb_max[axis]


def readHeader(br):
    """ "Global function to read only the header of a RenderPrimitive, used to fast file identification"""
    offset = br.readUInt()
    br.seek(offset)
    header_values = PrimObjectHeader()
    header_values.prims.read(br)
    header_values.property_flags = PrimObjectHeaderPropertyFlags(br.readUInt())
    header_values.bone_rig_resource_index = br.readUInt()
    br.readUInt()
    br.readUInt()
    header_values.min = br.readFloatVec(3)
    header_values.max = br.readFloatVec(3)
    return header_values


class RenderPrimitive:
    """
    RenderPrimitive class, represents the .prim file format.
    It contains a multitude of meshes and properties.
    The RenderPrimitive format has built-in support for: armatures, bounding boxes, collision and cloth physics.
    """

    def __init__(self):
        self.header = PrimObjectHeader()

    def read(self, br):
        offset = br.readUInt()
        br.seek(offset)
        self.header.read(br)

    def write(self, br):
        br.writeUInt64(420)  # PLACEHOLDER
        br.writeUInt64(0)  # padding
        header_offset = self.header.write(br)
        br.seek(0)
        br.writeUInt64(header_offset)

    def num_objects(self):
        num = 0
        for obj in self.header.object_table:
            if obj is not None:
                num = num + 1

        return num


def load_prim_mesh(prim, prim_name: str, mesh_index: int, load_textures=True):
    """
    Turn the prim data structure into a Blender mesh.
    Returns the generated Mesh
    """
    mesh = bpy.data.meshes.new(name=(str(prim_name) + "_" + str(mesh_index)))

    vert_locs = []
    loop_normals = []
    loop_cols = []

    material_index = prim.header.object_table[mesh_index].prim_object.material_id
    sub_mesh = prim.header.object_table[mesh_index].sub_mesh

    loop_uvs = [[] for _ in range(sub_mesh.num_uvchannels)]

    unique_verts = {}
    remap = []

    for vert in sub_mesh.vertexBuffer.vertices:
        pos = (vert.position[0], vert.position[1], vert.position[2])
        if pos not in unique_verts:
            unique_verts[pos] = len(vert_locs) // 3
            vert_locs.extend(pos)
        remap.append(unique_verts[pos])

    # Faces whose corners share a position, and repeats of a face, are not valid in Blender: mesh.validate() would
    # remove them, and the PRIM's normals would no longer line up with the remaining faces. They are left out here.
    kept_indices = []
    seen_faces = set()
    for face_start in range(0, len(sub_mesh.indices) - 2, 3):
        face = sub_mesh.indices[face_start:face_start + 3]
        corners = (remap[face[0]], remap[face[1]], remap[face[2]])
        key = tuple(sorted(corners))
        if key[0] == key[1] or key[1] == key[2] or key in seen_faces:
            continue
        seen_faces.add(key)
        kept_indices.extend(face)
    loop_vidxs = [remap[i] for i in kept_indices]

    mesh.vertices.add(len(vert_locs) // 3)
    mesh.vertices.foreach_set("co", vert_locs)

    mesh.loops.add(len(loop_vidxs))
    mesh.loops.foreach_set("vertex_index", loop_vidxs)

    num_faces = len(kept_indices) // 3
    mesh.polygons.add(num_faces)

    loop_starts = np.arange(0, 3 * num_faces, step=3)
    loop_totals = np.full(num_faces, 3)
    mesh.polygons.foreach_set("loop_start", loop_starts)
    mesh.polygons.foreach_set("loop_total", loop_totals)

    for index in kept_indices:
        vert = sub_mesh.vertexBuffer.vertices[index]
        loop_normals.append((vert.normal[0], vert.normal[1], vert.normal[2]))
        if load_textures:
            loop_cols.extend(
                [
                    vert.color[0] / 255,
                    vert.color[1] / 255,
                    vert.color[2] / 255,
                    vert.color[3] / 255,
                ]
            )
            for uv_i in range(sub_mesh.num_uvchannels):
                loop_uvs[uv_i].extend([vert.uv[uv_i][0], 1 - vert.uv[uv_i][1]])

    if load_textures:
        for uv_i in range(sub_mesh.num_uvchannels):
            name = "UVMap" if uv_i == 0 else "UVMap.%03d" % uv_i
            layer = mesh.uv_layers.new(name=name)
            layer.data.foreach_set("uv", loop_uvs[uv_i])

        # What the legacy mesh.vertex_colors.new made: a byte colour per corner.
        layer = mesh.color_attributes.new(name="Col", type='BYTE_COLOR', domain='CORNER')
        layer.data.foreach_set("color", loop_cols)

    mesh.update(calc_edges=True)

    # Validated before the custom normals are set: validating after left them broken in Blender 4.1, which then
    # crashed computing the normals on export. The invalid faces were left out above; should validating still remove
    # any, the PRIM's normals no longer match the loops, and Blender's own are used.
    mesh.validate()
    if len(mesh.loops) == len(loop_normals):
        mesh.normals_split_custom_set(loop_normals)
    else:
        log("WARNING", "Using computed normals for " + mesh.name + ": validating removed some of its faces.",
            "load_prim_mesh")
    if bpy.app.version < (4, 1, 0):
        mesh.use_auto_smooth = True

    mesh.polygons.foreach_set("use_smooth", [True] * len(mesh.polygons))

    mesh.update()

    # write the additional properties to the blender structure
    prim_mesh_obj = prim.header.object_table[mesh_index].prim_object

    lod = prim_mesh_obj.lodmask
    mask = []
    for bit in range(8):
        mask.append(0 != (lod & (1 << bit)))

    return mesh, material_index


def load_prim(filepath, lod_mask, temp_coll):
    """Imports a mesh from the given path"""

    prim_name = bpy.path.display_name_from_filepath(filepath)
    log("DEBUG", "Started reading PRIM: " + str(prim_name), "load_prim")

    fp = os.fsencode(filepath)
    file = open(fp, "rb")
    br = BinaryReader(file)
    prim = RenderPrimitive()
    prim.read(br)
    br.close()

    submeshes = []
    material_indices = []
    for submesh_index in range(prim.num_objects()):
        prim_submesh_obj = prim.header.object_table[submesh_index].prim_object
        lod = prim_submesh_obj.lodmask

        include_mesh = False
        for bit in range(8):
            bit_value = 0 != (lod & (1 << bit))
            if lod_mask[bit] == '1' and bit_value == 1:
                include_mesh = True
                break
        if not include_mesh or prim.header.object_table[submesh_index].cloth_id.isCage():
            continue
        mesh, material_index = load_prim_mesh(prim, prim_name, submesh_index)
        obj = bpy.data.objects.new(mesh.name, mesh)
        temp_coll.objects.link(obj)
        submeshes.append(obj)
        material_indices.append(material_index)

    return submeshes, material_indices


# The materials of the GLBs that NavKit makes of Hitman: Absolution's ALOCs: stairs, and the rest of the collision.
NAVKIT_COLLISION_MATERIALS = ("NavKitStairs", "NavKitCollision")


def load_glb(filepath, lod_mask, temp_coll):
    """Imports the meshes of one of Hitman: Absolution's PRIMs or ALOCs. NavKit writes each as a GLB with a node per mesh,
    named "<prim>_<index>_lod<mask>" for the levels of detail the mesh is drawn at."""
    existing = set(bpy.data.objects)
    existing_images = set(bpy.data.images)
    # The textures stay in their files beside the PRIM GLBs rather than being packed into the .blend, and are found by
    # their absolute paths.
    # Blender's importer prints several lines for every GLB; they are shown only with debug logs.
    if "DEBUG" in glacier2glb_enabled_log_levels:
        bpy.ops.import_scene.gltf(filepath=filepath, import_pack_images=False)
    else:
        with open(os.devnull, "w") as devnull,                 contextlib.redirect_stdout(devnull),                 contextlib.redirect_stderr(devnull):
            bpy.ops.import_scene.gltf(filepath=filepath, import_pack_images=False)
    for image in bpy.data.images:
        if image not in existing_images and image.filepath and not image.packed_file:
            image.filepath = os.path.normpath(bpy.path.abspath(image.filepath))
    imported = [obj for obj in bpy.data.objects if obj not in existing]
    # The meshes are filtered first, while their parents still exist; the other objects are removed after.
    others = [obj for obj in imported if obj.type != 'MESH']
    submeshes = []
    for obj in imported:
        if obj.type != 'MESH':
            continue
        # The copy and instance builds set each submesh's own transform, so whatever the importer put on the objects
        # (its Y up to Z up conversion, the root node) goes into the mesh.
        world_matrix = obj.matrix_world.copy()
        obj.parent = None
        obj.data.transform(world_matrix)
        obj.matrix_world = mathutils.Matrix.Identity(4)
        for collection in list(obj.users_collection):
            collection.objects.unlink(obj)
        lod_match = re.search(r"_lod([0-9A-Fa-f]{2})", obj.name)
        lod = int(lod_match.group(1), 16) if lod_match else 0xFF
        if not any(lod_mask[bit] == '1' and lod & (1 << bit) for bit in range(8)):
            bpy.data.objects.remove(obj, do_unlink=True)
            continue
        temp_coll.objects.link(obj)
        submeshes.append(obj)
    for obj in others:
        bpy.data.objects.remove(obj, do_unlink=True)
    # Blender numbers the materials of every GLB after the first that has them, but NavKit finds the stairs of the scene
    # mesh by the names of these.
    for obj in submeshes:
        for slot in obj.material_slots:
            name = re.sub(r"\.\d+$", "", slot.material.name) if slot.material else ""
            if name in NAVKIT_COLLISION_MATERIALS and slot.material.name != name:
                numbered = slot.material
                if name in bpy.data.materials:
                    slot.material = bpy.data.materials[name]
                    if numbered.users == 0:
                        bpy.data.materials.remove(numbered)
                else:
                    numbered.name = name
    return submeshes


# ALOC
class PhysicsCollisionLayerType(enum.IntEnum):
    COLLIDE_WITH_ALL = 0
    STATIC_COLLIDABLES_ONLY = 1
    DYNAMIC_COLLIDABLES_ONLY = 2
    STAIRS = 3
    SHOT_ONLY_COLLISION = 4
    DYNAMIC_TRASH_COLLIDABLES = 5
    KINEMATIC_COLLIDABLES_ONLY = 6
    STATIC_COLLIDABLES_ONLY_TRANSPARENT = 7
    DYNAMIC_COLLIDABLES_ONLY_TRANSPARENT = 8
    KINEMATIC_COLLIDABLES_ONLY_TRANSPARENT = 9
    STAIRS_STEPS = 10
    STAIRS_SLOPE = 11
    HERO_PROXY = 12
    ACTOR_PROXY = 13
    HERO_VR = 14
    CLIP = 15
    ACTOR_RAGDOLL = 16
    CROWD_RAGDOLL = 17
    LEDGE_ANCHOR = 18
    ACTOR_DYN_BODY = 19
    HERO_DYN_BODY = 20
    ITEMS = 21
    WEAPONS = 22
    COLLISION_VOLUME_HITMAN_ON = 23
    COLLISION_VOLUME_HITMAN_OFF = 24
    DYNAMIC_COLLIDABLES_ONLY_NO_CHARACTER = 25
    DYNAMIC_COLLIDABLES_ONLY_NO_CHARACTER_TRANSPARENT = 26
    COLLIDE_WITH_STATIC_ONLY = 27
    AI_VISION_BLOCKER = 28
    AI_VISION_BLOCKER_AMBIENT_ONLY = 29
    UNUSED_LAST = 30


class PhysicsCollisionPrimitiveType(enum.IntEnum):
    BOX = 0
    CAPSULE = 1
    SPHERE = 2
    NONE = 3


class PhysicsCollisionSettings(ctypes.Structure):
    _fields_ = [
        ("data_type", ctypes.c_uint32),
        ("collider_type", ctypes.c_uint32),
    ]


class ConvexMesh:
    def __init__(self):
        self.collision_layer = 0
        self.position = [0.0, 0.0, 0.0]
        self.rotation = [0.0, 0.0, 0.0, 0.0]
        self.vertex_count = 0
        self.vertices = []
        self.has_grb_data = 0
        self.edge_count = 0
        self.polygon_count = 0
        self.polygons_vertex_count = 0


class TriangleMesh:
    def __init__(self):
        self.collision_layer = 0
        self.serial_flags = 0
        self.vertex_count = 0
        self.triangle_count = 0
        self.vertices = []
        self.triangle_data = []


class Shatter:
    def __init__(self):
        self.collision_layer = 0
        self.vertex_count = 0
        self.triangle_count = 0


class PrimitiveBox:
    def __init__(self):
        self.half_extents = [0.0, 0.0, 0.0]
        self.collision_layer = 0
        self.position = [0.0, 0.0, 0.0]
        self.rotation = [0.0, 0.0, 0.0, 0.0]


class PrimitiveCapsule:
    def __init__(self):
        self.radius = 0.0
        self.length = 0.0
        self.collision_layer = 0
        self.position = [0.0, 0.0, 0.0]
        self.rotation = [0.0, 0.0, 0.0, 0.0]


class PrimitiveSphere:
    def __init__(self):
        self.radius = 0.0
        self.collision_layer = 0
        self.position = [0.0, 0.0, 0.0]
        self.rotation = [0.0, 0.0, 0.0, 0.0]


def collidable_layer(collision_layer):
    excluded_collision_layer_types = [
        # PhysicsCollisionLayerType.COLLIDE_WITH_ALL,
        # PhysicsCollisionLayerType.STATIC_COLLIDABLES_ONLY,
        # PhysicsCollisionLayerType.DYNAMIC_COLLIDABLES_ONLY,
        # PhysicsCollisionLayerType.STAIRS,
        # PhysicsCollisionLayerType.SHOT_ONLY_COLLISION,
        # PhysicsCollisionLayerType.DYNAMIC_TRASH_COLLIDABLES,
        # PhysicsCollisionLayerType.KINEMATIC_COLLIDABLES_ONLY,
        # PhysicsCollisionLayerType.STATIC_COLLIDABLES_ONLY_TRANSPARENT,
        # PhysicsCollisionLayerType.DYNAMIC_COLLIDABLES_ONLY_TRANSPARENT,
        # PhysicsCollisionLayerType.KINEMATIC_COLLIDABLES_ONLY_TRANSPARENT,
        # PhysicsCollisionLayerType.STAIRS_STEPS,
        # PhysicsCollisionLayerType.STAIRS_SLOPE,
        # PhysicsCollisionLayerType.HERO_PROXY,
        # PhysicsCollisionLayerType.ACTOR_PROXY,
        # PhysicsCollisionLayerType.HERO_VR,
        # PhysicsCollisionLayerType.CLIP,
        # PhysicsCollisionLayerType.ACTOR_RAGDOLL,
        # PhysicsCollisionLayerType.CROWD_RAGDOLL,
        # PhysicsCollisionLayerType.LEDGE_ANCHOR,
        # PhysicsCollisionLayerType.ACTOR_DYN_BODY,
        # PhysicsCollisionLayerType.HERO_DYN_BODY,
        # PhysicsCollisionLayerType.ITEMS,
        # PhysicsCollisionLayerType.WEAPONS,
        # PhysicsCollisionLayerType.COLLISION_VOLUME_HITMAN_ON,
        # PhysicsCollisionLayerType.COLLISION_VOLUME_HITMAN_OFF,
        # PhysicsCollisionLayerType.DYNAMIC_COLLIDABLES_ONLY_NO_CHARACTER,
        # PhysicsCollisionLayerType.DYNAMIC_COLLIDABLES_ONLY_NO_CHARACTER_TRANSPARENT,
        # PhysicsCollisionLayerType.COLLIDE_WITH_STATIC_ONLY,
        # PhysicsCollisionLayerType.AI_VISION_BLOCKER,
        # PhysicsCollisionLayerType.AI_VISION_BLOCKER_AMBIENT_ONLY,
        # PhysicsCollisionLayerType.UNUSED_LAST
    ]
    return collision_layer not in excluded_collision_layer_types


def read_convex_mesh_header(br, aloc_name):
    """Reads the PhysX chunks before a convex mesh's hull data: the NXS mesh chunk with its version and
    serial flags, and the ICE chunks with their versions, which differ between PhysX versions."""
    magic = bytes(br.readUByteVec(4))
    if magic != b"NXS\x01":
        log("WARNING", "Unexpected convex mesh header " + str(magic) + " at offset " + str(br.tell() - 4), aloc_name)
    br.readUByteVec(12)  # VCXM or CVXM, its version and serial flags
    while True:
        position = br.tell()
        if bytes(br.readUByteVec(4)) != b"ICE\x01":
            br.seek(position)
            return
        br.readUByteVec(8)  # CLCL, CVHL or CLHL and its version


def read_convex_mesh(br, aloc_name):
    # Start of first convex mesh, offset = 27
    # ---- Fixed header for each Convex Mesh sizeof = 80
    # CollisionLayer, position, rotation: sizeof = 36
    convex_mesh = ConvexMesh()
    convex_mesh.collision_layer = br.readUInt()
    br.readUInt()  # flags NavKit doesn't use
    convex_mesh.position = br.readFloatVec(3)
    convex_mesh.rotation = br.readFloatVec(4)
    # HITMAN 3's PhysX writes "NXS.VCXM\u{13}\0\0\0\0\0\0\0ICE.CLCL\u{8}\0\0\0ICE.CVHL\u{8}\0\0\0", 40 bytes, and
    # 007 First Light's "NXS.CVXM\u{d}\0\0\0\0\0\0\0ICE.CLHL\u{9}\0\0\0", 28 bytes.
    read_convex_mesh_header(br, aloc_name)
    # For first mesh, current position = 103 = 0x67
    # ---- Variable data for each Convex Mesh Hull
    # sizeof = 16 + 3*vertex_count + 20*polygon_count + polygons_vertex_count + 2*edge_count + 3*vertex_count + (if (has_grb_data) then 8*edge_count else 0)
    # Example: 00C87539307C6091:
    #  vertex_count: 8
    #  has_grb_data: false
    #  edge_count: 12
    #  polygon_count: 6
    #  polygons_vertex_count: 24
    #  sizeof variable data (no grb) = 16 + 24 + 120 + 24 + 24 + 24 + 0 = 232 = 0xE8
    #  sizeof variable data (with grb) = 16 + 24 + 120 + 24 + 24 + 24 + 96 = 328 = 0x148
    #  Total size (no grb) = 103 + 232 = 0x67 + 0xE8 = 335 = 0x14F
    #  Total size (with grb) = 103 + 328 = 0x67 + 0x148 = 431 = 0x1AF
    log("TRACE", "Starting to read variable convex mesh hull data. Current offset: " + str(br.tell()), aloc_name)
    convex_mesh.vertex_count = br.readUInt()
    log("TRACE", "Num vertices " + str(convex_mesh.vertex_count), aloc_name)

    grb_flag_and_edge_count = br.readUInt()
    convex_mesh.has_grb_data = 0x8000 & grb_flag_and_edge_count
    log("TRACE", "Has_grb_data " + str(convex_mesh.has_grb_data), aloc_name)

    convex_mesh.edge_count = 0x7FFF & grb_flag_and_edge_count
    log("TRACE", "edge_count " + str(convex_mesh.edge_count), aloc_name)
    convex_mesh.polygon_count = br.readUInt()
    log("TRACE", "polygon_count " + str(convex_mesh.polygon_count), aloc_name)
    convex_mesh.polygons_vertex_count = br.readUInt()
    log("TRACE", "polygons_vertex_count " + str(convex_mesh.polygons_vertex_count), aloc_name)
    vertices = []
    for _vertex_index in range(convex_mesh.vertex_count):
        vertices.append(br.readFloatVec(3))
    convex_mesh.vertices = vertices
    log("TRACE", "Finished reading vertices and metadata. Reading convex main hull data", aloc_name)

    # Unused because Blender can build the convex hull
    hull_polygon_data = 0
    for _polygon_index in range(convex_mesh.polygon_count):
        log("TRACE", "Reading 20 characters of HullPolygonData. Current offset: " + str(br.tell()), aloc_name)
        hull_polygon_data = br.readUByteVec(20)  # HullPolygonData
        log("TRACE", len(hull_polygon_data), aloc_name)
        # TODO: <------------------ Read past EOF Here on second convex mesh!
        if len(hull_polygon_data) < 20:
            break
    if len(hull_polygon_data) < 20:
        return
    _mHullDataVertexData8 = br.readUByteVec(
        convex_mesh.polygons_vertex_count)  # mHullDataVertexData8 for each polygon's vertices
    log("TRACE", "mHullDataVertexData8 " + str(_mHullDataVertexData8), aloc_name)
    _mHullDataFacesByEdges8 = br.readUByteVec(convex_mesh.edge_count * 2)  # mHullDataFacesByEdges8
    log("TRACE", "mHullDataFacesByEdges8 " + str(_mHullDataVertexData8), aloc_name)
    _mHullDataFacesByVertices8 = br.readUByteVec(convex_mesh.vertex_count * 3)  # mHullDataFacesByVertices8
    log("TRACE", "mHullDataFacesByVertices8 " + str(_mHullDataVertexData8), aloc_name)
    if convex_mesh.has_grb_data == 1:
        log("TRACE", "has_grb_data true. Reading edges. Current offset: " + str(br.tell()), aloc_name)
        _mEdges = br.readUByteVec(4 * 2 * convex_mesh.edge_count)  # mEdges
    else:
        log("TRACE", "has_grb_data false. No edges to read. Current offset: " + str(br.tell()), aloc_name)
    log("TRACE",
        "Finished reading main convex hull data. Reading remaining convex hull data. Current offset: " + str(br.tell()),
        aloc_name)
    # ---- End of Variable data for each Convex Mesh Hull

    # Remaining convex hull data
    zero = br.readFloat()  # 0
    log("TRACE", "This should be zero: " + str(zero) + " Current offset: " + str(br.tell()), aloc_name)
    # Local bounds
    bbox_min_x = br.readFloat()  # mHullData.mAABB.getMin(0)
    log("TRACE", "Bbox min x: " + str(bbox_min_x) + " Current offset: " + str(br.tell()), aloc_name)
    _bbox_min_y = br.readFloat()  # mHullData.mAABB.getMin(1)
    _bbox_min_z = br.readFloat()  # mHullData.mAABB.getMin(2)
    _bbox_max_x = br.readFloat()  # mHullData.mAABB.getMax(0)
    _bbox_max_y = br.readFloat()  # mHullData.mAABB.getMax(1)
    _bbox_max_z = br.readFloat()  # mHullData.mAABB.getMax(2)
    # Mass Info
    mass = br.readFloat()  # mMass
    log("TRACE", "Mass: " + str(mass) + " Current offset: " + str(br.tell()), aloc_name)
    br.readFloatVec(9)  # mInertia
    br.readFloatVec(3)  # mCenterOfMass.x
    gauss_map_flag = br.readFloat()
    log("TRACE", "Gauss Flag: " + str(gauss_map_flag), aloc_name)

    if gauss_map_flag == 1.0:
        log("TRACE", "Gauss Flag is 1.0, reading Gauss Data", aloc_name)
        br.readUByteVec(24)  # ICE.SUPM....ICE.GAUS....
        m_subdiv = br.readInt()  # mSVM->mData.m_subdiv
        log("TRACE", "m_subdiv: " + str(m_subdiv), aloc_name)

        num_samples = br.readInt()  # mSVM->mData.mNbSamples
        log("TRACE", "num_samples: " + str(num_samples), aloc_name)
        br.readUByteVec(num_samples * 2)
        br.readUByteVec(4)  # ICE.
        log("TRACE", "Reading VALE: Current offset: " + str(br.tell()), aloc_name)
        vale = br.readString(4)  # VALE
        log("TRACE", "Should say VALE: " + str(vale), aloc_name)
        br.readUByteVec(4)  # ....
        num_svm_verts = br.readInt()  # mSVM->mData.mNbVerts
        log("TRACE", "num_svm_verts: " + str(num_svm_verts), aloc_name)
        num_svm_adj_verts = br.readInt()  # mSVM->mData.mNbAdjVerts
        log("TRACE", "num_svm_adj_verts: " + str(num_svm_adj_verts), aloc_name)
        svm_max_index = br.readInt()  # maxIndex
        log("TRACE", "svm_max_index: " + str(svm_max_index), aloc_name)
        if svm_max_index <= 0xff:
            log("TRACE", "svm_max_index <= 0xff. File offset: " + str(br.tell()), aloc_name)
            br.readUByteVec(num_svm_verts)
        else:
            log("TRACE", "svm_max_index > 0xff. File offset: " + str(br.tell()), aloc_name)
            br.readUByteVec(num_svm_verts * 2)
        br.readUByteVec(num_svm_adj_verts)
        log("TRACE", "Finished Gauss Data. File offset: " + str(br.tell()), aloc_name)
    else:
        log("TRACE", "Gauss Flag is " + str(gauss_map_flag) + " No Gauss Data. File offset: " + str(br.tell()),
            aloc_name)
    _mRadius = br.readFloat()
    _mExtents_0 = br.readFloat()
    _mExtents_1 = br.readFloat()
    _mExtents_2 = br.readFloat()
    log("TRACE", "Finished reading Convex mesh. File offset: " + str(br.tell()), aloc_name)
    return convex_mesh


def read_triangle_mesh_bv4_v3(aloc_name, br, triangle_mesh):
    """Reads the rest of a triangle mesh after its BV4 structure's version when that is version 3, little-endian, as
    007 First Light's PhysX writes it."""
    br.readFloatVec(4)  # mBV4Tree.mLocalBounds: mCenter and mExtentsMagnitude
    br.readUByteVec(4)  # mBV4Tree.mInitData
    br.readFloatVec(6)  # mBV4Tree.mCenterOrMinCoeff and mBV4Tree.mExtentsOrMaxCoeff
    quantized = br.readUInt() != 0
    nb_nodes = br.readUInt()
    log("TRACE", "BV4 quantized: " + str(quantized) + ", nodes: " + str(nb_nodes), aloc_name)
    br.readUByteVec(nb_nodes * (16 if quantized else 28))  # BVDataPackedQ or BVDataPackedNQ nodes
    br.readFloat()  # mMeshData.mGeomEpsilon
    br.readFloatVec(6)  # mMeshData.mAABB
    br.readUByteVec(br.readUInt())  # mMeshData.mExtraTrigData, if any, after its size
    if (triangle_mesh.serial_flags >> 5) & 1 == 1:
        is_8bit = (triangle_mesh.serial_flags >> 2) & 1 == 1
        is_16bit = (triangle_mesh.serial_flags >> 3) & 1 == 1
        br.readUByteVec(triangle_mesh.triangle_count * 3 * (1 if is_8bit else 2 if is_16bit else 4))  # GRB triangles
        br.readUIntVec(triangle_mesh.triangle_count * 4)  # mGRB_triAdjacencies
        br.readUIntVec(triangle_mesh.triangle_count)  # mGRB_faceRemap
        br.readUByteVec(8)  # "BV32" and its version
        br.readFloatVec(4)  # mLocalBounds
        br.readUByteVec(4)  # mInitData
        for _packed_node_index in range(br.readUInt()):
            nb_packed_nodes = br.readUInt()
            br.readUByteVec(4 * nb_packed_nodes)  # mData
            br.readFloatVec(4 * nb_packed_nodes)  # mCenter
            br.readFloatVec(4 * nb_packed_nodes)  # mExtents
    log("TRACE", "Finished reading the triangle mesh. Current offset: " + str(br.tell()), aloc_name)
    return triangle_mesh


def read_triangle_mesh(aloc_name, br):
    # Start of first triangle mesh, offset = 27
    triangle_mesh = TriangleMesh()
    triangle_mesh.collision_layer = br.readUInt()
    br.readUByteVec(16)  # \0\0\0\0NXS.MESH....\u{15}\0\0\0
    # Offset: 47
    br.readUByteVec(4)  # midPhaseId
    log("TRACE", "Reading serial_flags. Current offset: " + str(br.tell()), aloc_name)

    triangle_mesh.serial_flags = br.readInt()
    # Example Serial Flag: 6 = 00000110: IMSF_FACE_REMAP | IMSF_8BIT_INDICES
    # IMSF_MATERIALS       =    (1 << 0), // ! < if set, the cooked mesh file contains per-triangle material indices
    # IMSF_FACE_REMAP      =    (1 << 1), // ! < if set, the cooked mesh file contains a remap table
    # IMSF_8BIT_INDICES    =    (1 << 2), // ! < if set, the cooked mesh file contains 8bit indices (topology)
    # IMSF_16BIT_INDICES   =    (1 << 3), // ! < if set, the cooked mesh file contains 16bit indices (topology)
    # IMSF_ADJACENCIES     =    (1 << 4), // ! < if set, the cooked mesh file contains adjacency structures
    # IMSF_GRB_DATA        =    (1 << 5)  // ! < if set, the cooked mesh file contains GRB data structures
    log("TRACE", "Reading Vertex_count: Current offset: " + str(br.tell()), aloc_name)
    triangle_mesh.vertex_count = br.readUInt()
    log("TRACE", "vertex_count: " + str(triangle_mesh.vertex_count), aloc_name)
    triangle_mesh.triangle_count = br.readUInt()
    log("TRACE", "triangle_count: " + str(triangle_mesh.triangle_count), aloc_name)
    vertices = []
    for vertex_index in range(triangle_mesh.vertex_count):
        vertex = br.readFloatVec(3)
        log("TRACE", "vertex " + str(vertex_index) + ": " + str(vertex), aloc_name)
        vertices.append(vertex)
    triangle_mesh.vertices = vertices
    # Check serial flag
    triangle_data = []
    log("TRACE", "serial Flags: " + str(triangle_mesh.serial_flags), aloc_name)
    is_8bit = (triangle_mesh.serial_flags >> 2) & 1 == 1
    log("TRACE", "is_8bit: " + str(is_8bit), aloc_name)
    is_16bit = (triangle_mesh.serial_flags >> 3) & 1 == 1
    log("TRACE", "is_16bit: " + str(is_16bit), aloc_name)
    if is_8bit:
        log("TRACE", "is_8bit. Reading triangle bytes", aloc_name)
        for triangle_index in range(triangle_mesh.triangle_count * 3):
            triangle_byte = br.readUByte()
            log("TRACE", "Triangle_byte: " + str(triangle_byte), aloc_name)
            triangle_data.append(triangle_byte)
    elif is_16bit:
        log("TRACE", "is_16bit. Reading triangle shorts", aloc_name)
        for triangle_index in range(triangle_mesh.triangle_count * 3):
            triangle_short = br.readUShort()
            log("TRACE", "Triangle_short: " + str(triangle_short), aloc_name)
            triangle_data.append(triangle_short)
    else:
        log("TRACE", "Not 8 or 16 bit. Reading triangle ints", aloc_name)
        for triangle_index in range(triangle_mesh.triangle_count * 3):
            triangle_int = br.readInt()
            log("TRACE", "Triangle_Int: " + str(triangle_int), aloc_name)
            triangle_data.append(triangle_int)
    triangle_mesh.triangle_data = triangle_data
    material_indices = (triangle_mesh.serial_flags >> 0) & 1 == 1
    log("TRACE", "material_indices: " + str(material_indices), aloc_name)

    if material_indices:
        br.readUByteVec(2 * triangle_mesh.triangle_count)  # material_indices
    face_remap = (triangle_mesh.serial_flags >> 1) & 1 == 1
    log("TRACE", "face_remap: " + str(face_remap), aloc_name)

    if face_remap:
        max_id = br.readInt()
        log("TRACE", "max_id: " + str(max_id), aloc_name)
        if max_id <= 0xff:
            face_remap_val = br.readUByteVec(triangle_mesh.triangle_count)
            log("TRACE", "face_remap_val 8bit: " + str(face_remap_val), aloc_name)

        elif max_id <= 0xffff:
            face_remap_val = br.readUByteVec(triangle_mesh.triangle_count * 2)
            log("TRACE", "face_remap_val 16bit: " + str(face_remap_val), aloc_name)
        else:
            for triangle_index in range(triangle_mesh.triangle_count):
                face_remap_val = br.readInt()
                log("TRACE", "face_remap_val int: " + str(face_remap_val), aloc_name)
    adjacencies = (triangle_mesh.serial_flags >> 4) & 1 == 1
    log("TRACE", "adjacencies: " + str(adjacencies), aloc_name)
    if adjacencies:
        for triangle_index in range(triangle_mesh.triangle_count * 3):
            br.readInt()
    # Write midPhaseStructure. Is it BV4? -> BV4TriangleMeshBuilder::saveMidPhaseStructure
    log("TRACE", "Reading BV4: Current offset: " + str(br.tell()), aloc_name)
    bv4 = br.readString(3)  # "BV4."
    br.readUByte()
    log("TRACE", "Should say BV4: " + str(bv4), aloc_name)
    # HITMAN 3's BV4 structure is version 1, big-endian.
    bv4_version_bytes = bytes(br.readUByteVec(4))
    bv4_version = int.from_bytes(bv4_version_bytes, "big")
    log("TRACE", "BV4 version: " + str(bv4_version_bytes), aloc_name)
    if bv4_version != 1:
        # 007 First Light's is version 3, little-endian.
        if int.from_bytes(bv4_version_bytes, "little") == 3:
            return read_triangle_mesh_bv4_v3(aloc_name, br, triangle_mesh)
        log("ERROR", "[ERROR] Error reading triangle mesh: Unexpected BV4 version.", aloc_name)
        # raise ValueError("[ERROR] Error reading triangle mesh " + aloc_name + ": Unexpected BV4 version. File offset: " + str(br.tell()))
        return -1
    br.readFloat()  # mData.mBV4Tree.mLocalBounds.mCenter.x
    br.readFloat()  # mData.mBV4Tree.mLocalBounds.mCenter.y
    br.readFloat()  # mData.mBV4Tree.mLocalBounds.mCenter.z
    br.readFloat()  # mData.mBV4Tree.mLocalBounds.mCenter.mExtentsMagnitude
    br.readUByteVec(4)  # mData.mBV4Tree.mInitData
    # #ifdef GU_BV4_QUANTIZED_TREE
    br.readFloat()  # mData.mBV4Tree.mCenterOrMinCoeff.x
    br.readFloat()  # mData.mBV4Tree.mCenterOrMinCoeff.y
    br.readFloat()  # mData.mBV4Tree.mCenterOrMinCoeff.z
    br.readFloat()  # mData.mBV4Tree.mExtentsOrMaxCoeff.x
    br.readFloat()  # mData.mBV4Tree.mExtentsOrMaxCoeff.y
    br.readFloat()  # mData.mBV4Tree.mExtentsOrMaxCoeff.z
    # endif
    log("TRACE", "Reading mNbNodes: Current offset: " + str(br.tell()), aloc_name)
    m_nb_nodes = br.readIntBigEndian()  # mData.mBV4Tree.mNbNodes
    log("TRACE", "mNbNodes: " + str(m_nb_nodes), aloc_name)

    for _mNbNodesIndex in range(m_nb_nodes):
        # #ifdef GU_BV4_QUANTIZED_TREE
        br.readUByteVec(12)  # node.mAABB.mData[0].mExtents
        # else
        # br.readFloatVec(6)  # node.mAABB.mCenter.x
        # endif
        br.readUByteVec(4)  # node.mData
    # End midPhaseStructure

    br.readFloat()  # mMeshData.mGeomEpsilon
    bbox_min_x = br.readFloat()  # mMeshData.mAABB.minimum.x
    log("TRACE", "mMeshData.mAABB.minimum.x: " + str(bbox_min_x), aloc_name)
    br.readFloat()  # mMeshData.mAABB.minimum.y
    br.readFloat()  # mMeshData.mAABB.minimum.z
    br.readFloat()  # mMeshData.mAABB.maximum.x
    br.readFloat()  # mMeshData.mAABB.maximum.y
    bbox_min_z = br.readFloat()  # mMeshData.mAABB.maximum.z
    log("TRACE", "mMeshData.mAABB.maximum.z: " + str(bbox_min_z), aloc_name)

    # if(mMeshData.mExtraTrigData)
    m_nbv_triangles = br.readInt()  # mMeshData.mNbTriangles
    log("TRACE", "m_nbv_triangles: " + str(m_nbv_triangles), aloc_name)

    br.readUByteVec(m_nbv_triangles)
    # else
    # br.readUByteVec(4)  # 0
    # endif

    # GRB Write
    has_grb = (triangle_mesh.serial_flags >> 5) & 1 == 1
    log("TRACE", "has_grb: " + str(has_grb), aloc_name)

    if has_grb:
        for _triangle_index in range(triangle_mesh.triangle_count * 3):
            if is_8bit:
                br.readUByte()
            elif is_16bit:
                br.readUByteVec(2)
            else:
                br.readInt()
        br.readUIntVec(triangle_mesh.triangle_count * 4)  # mMeshData.mGRB_triAdjacencies
        br.readUIntVec(triangle_mesh.triangle_count)  # mMeshData.mGRB_faceRemap
        # Write midPhaseStructure BV3 -> BV32TriangleMeshBuilder::saveMidPhaseStructure
        bv32 = br.readString(4)  # "BV32"
        log("TRACE", "Reading BV32: " + str(bv32) + " File Offset: " + str(br.tell()), aloc_name)
        br.readUByteVec(4)  # Bv32 Structure Version. If 1, the midPhaseStructure will be bigEndian
        br.readFloat()  # mData.mBV4Tree.mLocalBounds.mCenter.x
        br.readFloat()  # mData.mBV4Tree.mLocalBounds.mCenter.y
        br.readFloat()  # mData.mBV4Tree.mLocalBounds.mCenter.z
        br.readFloat()  # mData.mBV4Tree.mLocalBounds.mCenter.mExtentsMagnitude
        br.readUByteVec(4)  # mData.mBV4Tree.mInitData
        m_nb_packed_nodes = br.readInt()  # mData.mBV4Tree.m_nb_packed_nodes
        log("TRACE", "m_nb_packed_nodes: " + str(m_nb_packed_nodes), aloc_name)
        m_nb_packed_nodes_be = br.readIntBigEndian()  # mData.mBV4Tree.m_nb_packed_nodes
        log("TRACE", "m_nb_packed_nodes_be: " + str(m_nb_packed_nodes_be), aloc_name)
        for _mNbNodesIndex in range(m_nb_packed_nodes):
            m_nb_nodes = br.readInt(4)  # node.mNbNodes
            log("TRACE", "mNbNodes: " + str(m_nb_nodes), aloc_name)
            m_nb_nodes_be = br.readIntBigEndian(4)  # node.mNbNodes
            log("TRACE", "m_nb_nodes_be: " + str(m_nb_nodes_be), aloc_name)
            br.readUByteVec(4 * m_nb_nodes)  # node.mData
            br.readFloatVec(4 * m_nb_nodes)  # node.mCenter[0].x
            br.readFloatVec(4 * m_nb_nodes)  # node.mExtents[0].x
        # End midPhaseStructure
        # End GRB Write
    return triangle_mesh


class ShatterPiece:
    """A piece of what breaks into pieces: its bone, the bone of the piece it is a part of, and its ICP and CVX blocks."""

    def __init__(self, bone, parent, primitives, convex):
        self.bone = bone
        self.parent = parent
        self.primitives = primitives
        self.convex = convex


def read_shatter_pieces(data):
    """The pieces of a SHATTER_LINKED ALOC, which io_scene_glacier's file_aloc/linked.py describes. 007 First Light's
    pieces have 8 bytes more before their effect and their bounds after their shapes. Nothing in the header tells the
    games apart, but only one of the two layouts ends with the file."""
    for before_effect, after_shapes in ((12, 0), (20, 24)):
        pieces = []
        position = 27
        try:
            for _ in range(struct.unpack_from("<I", data, 23)[0]):
                bone, parent = struct.unpack_from("<II", data, position)
                position = data.index(b"\0", position + 8) + 1 + before_effect  # the bone's name
                position = data.index(b"\0", position) + 1  # the effect's path
                position += 4 + 4 * struct.unpack_from("<I", data, position)[0]  # the pieces it touches
                primitives, convex = struct.unpack_from("<II", data, position)
                position += 8
                shapes = data[position:position + primitives + convex]
                if (primitives and shapes[:4] != b"ICP\0") or (convex and shapes[primitives:][:4] != b"CVX\0"):
                    raise ValueError("a piece has no shapes where they should be")
                pieces.append(ShatterPiece(bone, parent, shapes[:primitives], shapes[primitives:]))
                position += primitives + convex + after_shapes
        except (ValueError, struct.error):
            continue
        if position == len(data):
            return pieces
    raise OSError("its pieces can't be read")


def intact_shatter_pieces(pieces):
    """The pieces whose shapes are the object's while it is intact: those that aren't a part of another, or the parts of
    one without shapes."""
    bones = {piece.bone for piece in pieces}
    left = [piece for piece in pieces if piece.parent not in bones or piece.parent == piece.bone]
    found = []
    seen = set()
    while left:
        piece = left.pop(0)
        if piece.bone in seen:
            continue
        seen.add(piece.bone)
        if piece.primitives or piece.convex:
            found.append(piece)
        else:
            left += [part for part in pieces if part.parent == piece.bone]
    return found


class Physics:
    def __init__(self):
        self.data_type = PhysicsDataType.NONE
        self.collision_type = PhysicsCollisionType.NONE
        self.convex_meshes = []
        self.convex_mesh_count = 0
        self.triangle_meshes = []
        self.triangle_mesh_count = 0
        self.primitive_count = []
        self.primitive_boxes = []
        self.primitive_boxes_count = 0
        self.primitive_capsules = []
        self.primitive_capsules_count = 0
        self.primitive_spheres = []
        self.primitive_spheres_count = 0
        self.shatters = []
        self.shatter_count = 0
        if not os.environ["PATH"].startswith(
                os.path.abspath(os.path.dirname(__file__))
        ):
            os.environ["PATH"] = (
                    os.path.abspath(os.path.dirname(__file__))
                    + os.pathsep
                    + os.environ["PATH"]
            )

    def add_shatter_shapes(self, piece, aloc_name):
        """Adds the shapes of a ShatterPiece to the convex meshes and primitives, placed in the object."""
        if piece.primitives:
            br = BinaryReader(io.BytesIO(piece.primitives))
            br.seek(4)  # ICP
            self.read_primitive_mesh(br, br.readUInt(), aloc_name)
            self.primitive_count = (self.primitive_boxes_count + self.primitive_capsules_count +
                                    self.primitive_spheres_count)
        if piece.convex:
            br = BinaryReader(io.BytesIO(piece.convex))
            br.seek(4)  # CVX
            for _ in range(br.readUInt()):
                mesh = read_convex_mesh(br, aloc_name)
                x, y, z, w = mesh.rotation
                matrix = mathutils.Matrix.LocRotScale(
                    mathutils.Vector(mesh.position), mathutils.Quaternion((w, x, y, z)), None)
                mesh.vertices = [list(matrix @ mathutils.Vector(vertex)) for vertex in mesh.vertices]
                self.convex_meshes.append(mesh)
                self.convex_mesh_count += 1

    def read_primitive_mesh(self, br, primitive_count, aloc_name):
        for primitive_index in range(primitive_count):  # size of box = 52
            primitive_type = br.readString(3).decode("utf-8")
            log("TRACE", "Loading primitive " + str(primitive_index + 1) + " / " + str(
                primitive_count) + " with type: " + primitive_type, aloc_name)
            br.readUByteVec(1)
            if primitive_type == "BOX":
                log("TRACE", "Loading Primitive Box", aloc_name)
                primitive_box = PrimitiveBox()
                # 31
                primitive_box.half_extents = br.readFloatVec(3)
                # 43
                primitive_box.collision_layer = br.readUInt64()
                # 51
                primitive_box.position = br.readFloatVec(3)
                # 63
                primitive_box.rotation = br.readFloatVec(4)
                # 79
                log("TRACE",
                    "Primitive Box: Pos: " + str(primitive_box.position[0]) + str(primitive_box.position[1]) + str(
                        primitive_box.position[2]), aloc_name)
                log("TRACE", "Primitive Box: half_extents: " + str(primitive_box.half_extents[0]) + str(
                    primitive_box.half_extents[1]) + str(primitive_box.half_extents[2]), aloc_name)
                log("TRACE",
                    "Primitive Box: rotation: " + str(primitive_box.rotation[0]) + str(primitive_box.rotation[1]) + str(
                        primitive_box.rotation[2]) + str(primitive_box.rotation[3]), aloc_name)
                log("TRACE", "Primitive Box: collision_layer: " + str(primitive_box.collision_layer), aloc_name)
                self.primitive_boxes_count += 1
                self.primitive_boxes.append(primitive_box)

            elif primitive_type == "CAP":
                primitive_capsule = PrimitiveCapsule()
                primitive_capsule.radius = br.readFloat()
                primitive_capsule.length = br.readFloat()
                primitive_capsule.collision_layer = br.readUInt64()
                primitive_capsule.position = br.readFloatVec(3)
                primitive_capsule.rotation = br.readFloatVec(4)
                self.primitive_capsules_count += 1
                self.primitive_capsules.append(primitive_capsule)
            elif primitive_type == "SPH":
                primitive_sphere = PrimitiveSphere()
                primitive_sphere.radius = br.readFloat()
                primitive_sphere.collision_layer = br.readUInt64()
                primitive_sphere.position = br.readFloatVec(3)
                primitive_sphere.rotation = br.readFloatVec(4)
                self.primitive_spheres_count += 1
                self.primitive_spheres.append(primitive_sphere)

    def read(self, filepath):
        aloc_name = bpy.path.display_name_from_filepath(filepath)

        log("TRACE", "Loading aloc file " + aloc_name, aloc_name)
        file_size = os.path.getsize(filepath)
        if file_size == 19:
            log("TRACE", "Skipping header only ALOC: " + aloc_name, aloc_name)
            return -2

        try:
            file = open(os.fsencode(filepath), "rb")
        except OSError as err:
            log("ERROR", "Unable to open ALOC " + aloc_name + ". Error message: " + str(err), aloc_name)
            return -1
        br = BinaryReader(file)
        try:
            return self._read_contents(br, aloc_name)
        except (OSError, struct.error, ValueError, UnicodeDecodeError) as err:
            log("ERROR", "Error reading ALOC " + aloc_name + ". Error message: " + str(err), aloc_name)
            return -1
        finally:
            br.close()

    def _read_contents(self, br, aloc_name):
        # Header + MeshType Header: sizeof = 23
        self.data_type = br.readUInt()
        self.collision_type = br.readUInt()
        br.readUByteVec(11)  # "ID\0\0\0\u{5}PhysX"
        mesh_type = br.readString(3).decode("utf-8")  # Mesh Type ("CVX", "TRI", "ICP", "BCP")
        log("TRACE", "Data type: " + str(PhysicsDataType(self.data_type)), aloc_name)
        log("TRACE", "Current Mesh type: " + mesh_type, aloc_name)
        try:
            br.readUByte()  # .
        except struct.error as err:
            log("ERROR", "Error reading ALOC " + aloc_name + ". Error message: " + str(err), aloc_name)
            br.close()
            return -1

        # End of header. Current offset = 23

        if self.data_type == PhysicsDataType.CONVEX_MESH_AND_TRIANGLE_MESH:
            self.convex_mesh_count = br.readUInt()
            for convex_mesh_index in range(self.convex_mesh_count):
                log("TRACE", "Loading Convex mesh " + str(convex_mesh_index + 1) + " of " + str(self.convex_mesh_count),
                    aloc_name)
                self.convex_meshes.append(read_convex_mesh(br, aloc_name))
            mesh_type = br.readString(3).decode("utf-8")  # Mesh Type ("TRI")
            br.readUByte()  # .
            log("TRACE", "Current Mesh type: " + mesh_type, aloc_name)
            self.triangle_mesh_count = br.readUInt()
            for triangle_mesh_index in range(self.triangle_mesh_count):
                log("TRACE",
                    "Loading Triangle mesh " + str(triangle_mesh_index + 1) + " of " + str(self.triangle_mesh_count),
                    aloc_name)
                mesh = read_triangle_mesh(aloc_name, br)
                if mesh != -1:
                    self.triangle_meshes.append(mesh)
                else:
                    log("ERROR", "Can't continue loading current ALOC " + aloc_name + ". Returning loaded meshes.",
                        aloc_name)
                    self.triangle_mesh_count = triangle_mesh_index
                    br.close()
                    return 0
            br.close()
            return 0
        elif self.data_type == PhysicsDataType.CONVEX_MESH_AND_PRIMITIVE:
            log("TRACE", "Loading Convex Mesh and Primitives for ALOC: " + aloc_name, aloc_name)
            self.convex_mesh_count = br.readUInt()
            for convex_mesh_index in range(self.convex_mesh_count):
                log("TRACE", "Loading Convex mesh " + str(convex_mesh_index + 1) + " of " + str(self.convex_mesh_count),
                    aloc_name)
                self.convex_meshes.append(read_convex_mesh(br, aloc_name))
            br.readString(3).decode("utf-8")  # Mesh Type ("ICP")
            br.readUByte()  # .
            log("TRACE", "Done loading convex meshes. Reading primitive meshes. File offset: " + str(br.tell()),
                aloc_name)
            self.primitive_count = br.readUInt()
            log("TRACE", "Loading Primitive mesh", aloc_name)
            self.read_primitive_mesh(br, self.primitive_count, aloc_name)
            br.close()
            return 0
        elif self.data_type == PhysicsDataType.TRIANGLE_MESH_AND_PRIMITIVE:
            self.triangle_mesh_count = br.readUInt()
            for triangle_mesh_index in range(self.triangle_mesh_count):
                log("TRACE",
                    "Loading Triangle mesh " + str(triangle_mesh_index + 1) + " of " + str(self.triangle_mesh_count),
                    aloc_name)
                self.triangle_meshes.append(read_triangle_mesh(aloc_name, br))
            br.readString(3).decode("utf-8")  # Mesh Type ("ICP")
            br.readUByte()  # .
            self.primitive_count = br.readUInt()
            log("TRACE", "Loading Primitive mesh", aloc_name)
            self.read_primitive_mesh(br, self.primitive_count, aloc_name)
            br.close()
            return 0
        elif self.data_type == PhysicsDataType.SHATTER_LINKED:
            br.seek(0)
            self.shatters = read_shatter_pieces(br.file.read())
            br.close()
            self.shatter_count = len(self.shatters)
            for piece in intact_shatter_pieces(self.shatters):
                self.add_shatter_shapes(piece, aloc_name)
            return 0
        elif mesh_type == "CVX":
            if self.data_type != PhysicsDataType.CONVEX_MESH:
                log("WARNING", "data_type " + str(PhysicsDataType(
                    self.data_type)) + " does not match magic string " + mesh_type + " for " + aloc_name, aloc_name)
            self.convex_mesh_count = br.readUInt()
            for convex_mesh_index in range(self.convex_mesh_count):
                log("TRACE", "Loading Convex mesh " + str(convex_mesh_index + 1) + " of " + str(self.convex_mesh_count),
                    aloc_name)
                self.convex_meshes.append(read_convex_mesh(br, aloc_name))
            br.close()
            return 0
        elif mesh_type == "TRI":
            if self.data_type != PhysicsDataType.TRIANGLE_MESH:
                log("WARNING", "data_type " + str(PhysicsDataType(
                    self.data_type)) + " does not match magic string " + mesh_type + " for " + aloc_name, aloc_name)
            self.triangle_mesh_count = br.readUInt()
            for triangle_mesh_index in range(self.triangle_mesh_count):
                log("TRACE",
                    "Loading Triangle mesh " + str(triangle_mesh_index + 1) + " of " + str(self.triangle_mesh_count),
                    aloc_name)
                mesh = read_triangle_mesh(aloc_name, br)
                if mesh != -1:
                    self.triangle_meshes.append(mesh)
                else:
                    log("ERROR", "Can't continue loading current ALOC: " + aloc_name + ". Returning loaded meshes.",
                        aloc_name)
                    self.triangle_mesh_count = triangle_mesh_index
                    br.close()
                    return 0
            br.close()
            return 0
        elif mesh_type == "ICP":
            if self.data_type != PhysicsDataType.PRIMITIVE:
                log("WARNING", "data_type " + str(PhysicsDataType(
                    self.data_type)) + " does not match magic string " + mesh_type + " for " + aloc_name, aloc_name)
            log("TRACE", "Found primitive", aloc_name)
            primitive_count = br.readUInt()
            # 27
            self.read_primitive_mesh(br, primitive_count, aloc_name)
            self.primitive_count = self.primitive_capsules_count + self.primitive_boxes_count + self.primitive_spheres_count
            log("TRACE", "mesh_type == ICP ALOC: " + aloc_name, aloc_name)
            # raise(Exception("mesh_type == ICP")) # TODO: Verify that ICP meshes work properly
            br.close()
            return 0
        log("ERROR", "Problem reading aloc: data_type: " + str(self.data_type) + " mesh_type: " + str(mesh_type),
            aloc_name)

        br.close()
        return -1

    def set_collision_settings(self, settings):
        self.lib.SetCollisionSettings(ctypes.byref(settings))

    def add_convex_mesh(self, vertices_list, indices_list, collider_layer):
        vertices = (ctypes.c_float * len(vertices_list))(*vertices_list)
        indices = (ctypes.c_uint32 * len(indices_list))(*indices_list)
        self.lib.AddConvexMesh(
            len(vertices_list),
            vertices,
            int(len(indices_list) / 3),
            indices,
            collider_layer,
        )

    def add_triangle_mesh(self, vertices_list, indices_list, collider_layer):
        vertices = (ctypes.c_float * len(vertices_list))(*vertices_list)
        indices = (ctypes.c_uint32 * len(indices_list))(*indices_list)
        self.lib.AddTriangleMesh(
            len(vertices_list),
            vertices,
            int(len(indices_list) / 3),
            indices,
            collider_layer,
        )

    def add_primitive_box(
            self, half_extents_list, collider_layer, position_list, rotation_list
    ):
        half_extents = (ctypes.c_float * len(half_extents_list))(*half_extents_list)
        position = (ctypes.c_float * len(position_list))(*position_list)
        rotation = (ctypes.c_float * len(rotation_list))(*rotation_list)
        self.lib.AddPrimitiveBox(half_extents, collider_layer, position, rotation)

    def add_primitive_capsule(
            self, radius, length, collider_layer, position_list, rotation_list
    ):
        position = (ctypes.c_float * len(position_list))(*position_list)
        rotation = (ctypes.c_float * len(rotation_list))(*rotation_list)
        self.lib.AddPrimitiveCapsule(radius, length, collider_layer, position, rotation)

    def add_primitive_sphere(
            self, radius, collider_layer, position_list, rotation_list
    ):
        position = (ctypes.c_float * len(position_list))(*position_list)
        rotation = (ctypes.c_float * len(rotation_list))(*rotation_list)
        self.lib.AddPrimitiveSphere(radius, collider_layer, position, rotation)


def read_aloc(filepath):
    aloc = Physics()
    return_val = aloc.read(filepath)
    if return_val == -1:
        log("ERROR", "Failed to read ALOC from file: " + filepath + ".", "read_aloc")
        return -1
    log("TRACE", "Finished reading ALOC from file: " + filepath + ".", "read_aloc")

    return aloc


def convex_hull(bm):
    bmesh.ops.convex_hull(bm, input=bm.verts)


def finalize_aloc_mesh(bm, obj):
    bm.to_mesh(obj.data)
    obj.data.polygons.foreach_set("use_smooth", [False] * len(obj.data.polygons))
    bm.free()


def create_new_object(name, collision_type, data_type, temp_coll):
    log("TRACE", "Creating new object for ALOC: " + name + " with collision type: "
        + str(collision_type) + " and data type: " + str(data_type), "create_new_object")
    mesh = bpy.data.meshes.new(name)
    obj = bpy.data.objects.new(name, mesh)
    temp_coll.objects.link(obj)
    log("TRACE", "Finished Creating new object for ALOC: " + name, "create_new_object")
    return obj


def load_triangle_mesh_objects(aloc, aloc_name, bm):
    for mesh_index in range(aloc.triangle_mesh_count):
        m = aloc.triangle_meshes[mesh_index]
        bmv = []
        if collidable_layer(m.collision_layer):
            log("TRACE", "Adding vertices to TriangleMesh", "load_aloc")
            for v in m.vertices:
                bmv.append(bm.verts.new(v))
            d = m.triangle_data
            log("TRACE", "Adding faces to TriangleMesh", "load_aloc")
            for i in range(0, len(d), 3):
                face = (bmv[d[i]], bmv[d[i + 1]], bmv[d[i + 2]])
                try:
                    bm.faces.new(face)
                except ValueError as err:
                    log("TRACE", "[ERROR] Could not add face to TriangleMesh: " + str(err), "load_aloc")
        else:
            log("TRACE", "Skipping Non-collidable ALOC mesh: " + aloc_name + " with mesh index: " + str(
                mesh_index) + " and collision layer type: " + str(m.collision_layer), "load_aloc")


def load_convex_mesh_objects(aloc, aloc_name, bm):
    for mesh_index in range(aloc.convex_mesh_count):
        log("TRACE", " " + aloc_name + " convex mesh " + str(mesh_index) + " / " + str(aloc.convex_mesh_count),
            "load_aloc")
        m = aloc.convex_meshes[mesh_index]
        if collidable_layer(m.collision_layer):
            input_verts = []
            for v in m.vertices:
                input_verts.append(bm.verts.new(v))

            res = bmesh.ops.convex_hull(bm, input=input_verts)
            if 'geom_unused' in res:
                bmesh.ops.delete(bm, geom=res['geom_unused'], context='VERTS')
        else:
            log("TRACE", "Skipping Non-collidable ALOC mesh: " + aloc_name + " with mesh index: " + str(
                mesh_index) + " and collision layer type: " + str(m.collision_layer), "load_aloc")


def load_primitive_mesh_objects(aloc, aloc_name, bm):
    log("TRACE", "Primitive Type", "load_aloc")
    log("TRACE", "Primitive count: " + str(aloc.primitive_count), "load_aloc")
    log("TRACE", "Primitive Box count: " + str(aloc.primitive_boxes_count), "load_aloc")
    log("TRACE", "Primitive Spheres count: " + str(aloc.primitive_spheres_count), "load_aloc")
    log("TRACE", "Primitive Capsules count: " + str(aloc.primitive_capsules_count), "load_aloc")
    for mesh_index, box in enumerate(aloc.primitive_boxes):
        if collidable_layer(box.collision_layer):
            log("TRACE", "Primitive Box", "load_aloc")

            loc = mathutils.Vector((box.position[0], box.position[1], box.position[2]))
            if len(box.rotation) == 4:
                rot = mathutils.Quaternion((box.rotation[3], box.rotation[0], box.rotation[1], box.rotation[2]))
            else:
                x = box.rotation[0]
                y = box.rotation[1]
                z = box.rotation[2]
                w = math.sqrt(max(0.0, 1.0 - (x * x + y * y + z * z)))
                rot = mathutils.Quaternion((w, x, y, z))

            mat = mathutils.Matrix.LocRotScale(loc, rot, None)

            bmv = []
            sx = box.half_extents[0]
            sy = box.half_extents[1]
            sz = box.half_extents[2]
            vertices = [
                [sx, sy, -sz],
                [sx, -sy, -sz],
                [-sx, -sy, -sz],
                [-sx, sy, -sz],
                [sx, sy, sz],
                [sx, -sy, sz],
                [-sx, -sy, sz],
                [-sx, sy, sz]
            ]
            for v in vertices:
                bmv.append(bm.verts.new(mat @ mathutils.Vector(v)))
            # Each faces out: Recast only takes a face for ground when it faces up.
            bm.faces.new((bmv[0], bmv[1], bmv[2], bmv[3]))  # bottom
            bm.faces.new((bmv[7], bmv[6], bmv[5], bmv[4]))  # top
            bm.faces.new((bmv[4], bmv[5], bmv[1], bmv[0]))  # right
            bm.faces.new((bmv[6], bmv[7], bmv[3], bmv[2]))  # left
            bm.faces.new((bmv[0], bmv[3], bmv[7], bmv[4]))  # back
            bm.faces.new((bmv[5], bmv[6], bmv[2], bmv[1]))  # front
        else:
            log("TRACE", "Skipping Non-collidable ALOC mesh: " + aloc_name + " with mesh index: " + str(
                mesh_index) + " and collision layer type: " + str(box.collision_layer), "load_aloc")
    for mesh_index, sphere in enumerate(aloc.primitive_spheres):
        if collidable_layer(sphere.collision_layer):
            log("TRACE", "Primitive Sphere", "load_aloc")

            loc = mathutils.Vector((sphere.position[0], sphere.position[1], sphere.position[2]))
            rot = mathutils.Euler((sphere.rotation[0], sphere.rotation[1], sphere.rotation[2])).to_quaternion()
            mat = mathutils.Matrix.LocRotScale(loc, rot, None)

            bmesh.ops.create_uvsphere(bm, u_segments=32, v_segments=16, radius=sphere.radius, matrix=mat)
        else:
            log("TRACE", "Skipping Non-collidable ALOC mesh: " + aloc_name + " with mesh index: " + str(
                mesh_index) + " and collision layer type: " + str(sphere.collision_layer), "load_aloc")
    for mesh_index, capsule in enumerate(aloc.primitive_capsules):
        if collidable_layer(capsule.collision_layer):
            log("TRACE", "Primitive Capsule", "load_aloc")

            loc = mathutils.Vector((capsule.position[0], capsule.position[1], capsule.position[2]))
            if len(capsule.rotation) == 4:
                rot = mathutils.Quaternion(
                    (capsule.rotation[3], capsule.rotation[0], capsule.rotation[1], capsule.rotation[2]))
            else:
                x = capsule.rotation[0]
                y = capsule.rotation[1]
                z = capsule.rotation[2]
                w = math.sqrt(max(0.0, 1.0 - (x * x + y * y + z * z)))
                rot = mathutils.Quaternion((w, x, y, z))

            mat = mathutils.Matrix.LocRotScale(loc, rot, None)

            # PhysX's capsules lie along their X axis, and have half the length of their cylinder.
            mat = mat @ mathutils.Matrix.Rotation(math.pi / 2, 4, "Y")
            z_offset = capsule.length
            cylinder_height = 2 * capsule.length

            bmesh.ops.create_uvsphere(bm, u_segments=32, v_segments=16, radius=capsule.radius,
                                      matrix=mat @ mathutils.Matrix.Translation((0, 0, z_offset)))
            bmesh.ops.create_cone(bm, cap_ends=False, cap_tris=False, segments=32, radius1=capsule.radius,
                                  radius2=capsule.radius, depth=cylinder_height, matrix=mat)
            bmesh.ops.create_uvsphere(bm, u_segments=32, v_segments=16, radius=capsule.radius,
                                      matrix=mat @ mathutils.Matrix.Translation((0, 0, -z_offset)))
        else:
            log("TRACE", "Skipping Non-collidable ALOC mesh: " + aloc_name + " with mesh index: " + str(
                mesh_index) + " and collision layer type: " + str(capsule.collision_layer), "load_aloc")


def load_aloc(filepath, temp_coll):
    """Imports an ALOC mesh from the given path"""

    aloc_name = bpy.path.display_name_from_filepath(filepath)
    aloc = read_aloc(filepath)
    if aloc == -1:
        log("ERROR", "Failed to read Mesh ALOC file " + filepath, "load_aloc")
        return -1, []
    if aloc.collision_type == PhysicsCollisionType.RIGIDBODY:
        return aloc, []

    # Some of 007 First Light's ALOCs have no shapes.
    if aloc.data_type == PhysicsDataType.NONE:
        log("DEBUG", "ALOC " + aloc_name + " has no shapes.", "load_aloc")
        return aloc, []

    log("TRACE", "Converting ALOC: " + aloc_name + " to blender mesh.", aloc_name)

    aloc_obj = create_new_object(aloc_name + "_original_" + str(aloc.collision_type) + "_" + str(aloc.data_type),
                                 aloc.collision_type, aloc.data_type, temp_coll)
    bm = bmesh.new()

    if aloc.data_type == PhysicsDataType.CONVEX_MESH_AND_TRIANGLE_MESH:
        log("TRACE", "Converting Convex Mesh and Triangle Mesh ALOC " + aloc_name + " to blender mesh", "load_aloc")
        load_convex_mesh_objects(aloc, aloc_name, bm)
        load_triangle_mesh_objects(aloc, aloc_name, bm)
    elif aloc.data_type == PhysicsDataType.CONVEX_MESH:
        log("TRACE", "Converting Convex Mesh ALOC " + aloc_name + " to blender mesh", "load_aloc")
        load_convex_mesh_objects(aloc, aloc_name, bm)
    elif aloc.data_type == PhysicsDataType.TRIANGLE_MESH:
        log("TRACE", "Converting Triangle Mesh ALOC " + aloc_name + " to blender mesh", "load_aloc")
        load_triangle_mesh_objects(aloc, aloc_name, bm)
    elif aloc.data_type == PhysicsDataType.PRIMITIVE:
        log("TRACE", "Converting Primitive Mesh ALOC " + aloc_name + " to blender mesh", "load_aloc")
        load_primitive_mesh_objects(aloc, aloc_name, bm)
    elif aloc.data_type in (PhysicsDataType.CONVEX_MESH_AND_PRIMITIVE, PhysicsDataType.SHATTER_LINKED):
        log("TRACE", "Converting Convex Mesh and Primitive Mesh ALOC " + aloc_name + " to blender mesh", "load_aloc")
        load_convex_mesh_objects(aloc, aloc_name, bm)
        load_primitive_mesh_objects(aloc, aloc_name, bm)
    elif aloc.data_type == PhysicsDataType.TRIANGLE_MESH_AND_PRIMITIVE:
        log("TRACE", "Converting Vertex Mesh and Primitive Mesh ALOC " + aloc_name + " to blender mesh", "load_aloc")
        load_triangle_mesh_objects(aloc, aloc_name, bm)
        load_primitive_mesh_objects(aloc, aloc_name, bm)
    else:
        log("ERROR", "Unknown data type: " + str(aloc.data_type) + " for Mesh ALOC " + aloc_name, "load_aloc")
        return -1, []

    finalize_aloc_mesh(bm, aloc_obj)
    log("TRACE", "Finished converting ALOC: " + aloc_name + " to blender mesh.", aloc_name)
    return aloc, [aloc_obj]


texture_to_material_map = {}


def has_aloc(mesh):
    """Whether a mesh of the scene has collision: NavKitSDKMod sends an empty or "null" ALOC hash for one without."""
    aloc_hash = mesh.get('alocHash') or ""
    return aloc_hash != "" and aloc_hash.lower() != "null"


# Water surfaces (meshes the Editor SDK mod flags with "isWater") get this material in the scene mesh. NavKit reads it
# to keep water out of the navmesh and to draw it blue, and the GFX map builder reads it to find the water.
NAVKIT_WATER_MATERIAL = "NavKitWater"
NAVKIT_WATER_COLOR = (0.2, 0.45, 0.95, 1.0)


def use_material_nodes(material):
    """Gives @p material a node tree. Blender 5 materials always have one, and Material.use_nodes is deprecated there."""
    if bpy.app.version < (5, 0, 0):
        material.use_nodes = True


def water_material():
    material = bpy.data.materials.get(NAVKIT_WATER_MATERIAL)
    if material is None:
        material = bpy.data.materials.new(NAVKIT_WATER_MATERIAL)
        material.diffuse_color = NAVKIT_WATER_COLOR
        if material.node_tree is None:
            use_material_nodes(material)
        bsdf = material.node_tree.nodes.get("Principled BSDF") if material.node_tree else None
        if bsdf is not None:
            bsdf.inputs["Base Color"].default_value = NAVKIT_WATER_COLOR
    return material


def apply_water_material(obj):
    obj.data.materials.clear()
    obj.data.materials.append(water_material())
    for polygon in obj.data.polygons:
        polygon.material_index = 0


def is_water_object(obj):
    data = obj.original.data if obj.original is not None else obj.data
    return data is not None and any(
        material is not None and material.name == NAVKIT_WATER_MATERIAL for material in data.materials)


# The folders, in the output folder, of what NavKit makes of a 007 First Light scene's textures and of those of a
# HITMAN 3 scene's vehicles and glass, and the file there that names the textures of each material.
KNT_TEXTURES_FOLDER = "knt-textures"
HM3_TEXTURES_FOLDER = "hm3-textures"
NAVKIT_MATERIALS_FILE = "navkit_materials.json"


def load_navkit_materials(output_dir, folder):
    """The textures, by MATI hash, that NavKit made in a folder of the output folder."""
    path = os.path.join(output_dir, folder, NAVKIT_MATERIALS_FILE)
    if not os.path.isfile(path):
        # A HITMAN 3 scene may have neither.
        log("WARNING" if folder == KNT_TEXTURES_FOLDER else "DEBUG", "NavKit made no textures at " + path,
            "glacier2glb")
        return {}
    with open(path, encoding="utf-8") as file:
        return {mati_hash: {**textures, "hash": mati_hash, "folder": folder, "extension": ".png"}
                for mati_hash, textures in json.load(file).items()}


def srgb_to_linear(channel):
    return channel / 12.92 if channel <= 0.04045 else ((channel + 0.055) / 1.055) ** 2.4


def add_texture(obj, path_to_tga_dir, mati_hash, diffuse_hash, normal_hash, specular_hash, extension=".TGA",
                color=None):
    diffuse_tga_path = os.path.join(path_to_tga_dir, diffuse_hash + extension)
    normal_tga_path = os.path.join(path_to_tga_dir, normal_hash + extension)
    specular_tga_path = os.path.join(path_to_tga_dir, specular_hash + extension)
    if not os.path.exists(diffuse_tga_path):
        log("ERROR", "Cannot add texture, Diffuse texture file not found at: " + str(diffuse_tga_path), "add_textures")
        return
    if not os.path.exists(normal_tga_path):
        log("TRACE", "Normal texture file not found at: " + str(normal_tga_path), "add_textures")
    else:
        normal_tga_path = os.path.abspath(normal_tga_path)
    if not os.path.exists(specular_tga_path):
        log("TRACE", "Specular texture file not found at: " + str(specular_tga_path), "add_textures")
    else:
        specular_tga_path = os.path.abspath(specular_tga_path)
    diffuse_tga_path = os.path.abspath(diffuse_tga_path)
    log("TRACE", "Diffuse TGA filepath: " + diffuse_tga_path, "add_textures")

    if mati_hash in texture_to_material_map:
        mat = texture_to_material_map[mati_hash]
    else:
        material_name = mati_hash + "_Material"
        mat = bpy.data.materials.new(name=material_name)
        use_material_nodes(mat)
        
        # Enable transparency (Updated for Blender 4.3 EEVEE Next)
        # Set the master blend_method first
        if hasattr(mat, "blend_method"):
            mat.blend_method = 'HASHED'

        # Set EEVEE Next specific properties
        if hasattr(mat, "eevee"):
            mat.eevee.transparent_render_method = 'DITHERED'
            # Ensure shadows also respect the alpha mask
            mat.eevee.shadow_method = 'HASHED'
        elif hasattr(mat, "shadow_method"):
            mat.shadow_method = 'HASHED'

        nodes = mat.node_tree.nodes
        links = mat.node_tree.links
        nodes.clear()
        node_output = nodes.new(type='ShaderNodeOutputMaterial')
        node_output.location = (700, 0)

        # The Principled BSDF, in every Blender version: it is the only BSDF whose textures the glTF exporter writes.
        invert_type = 'ShaderNodeInvert'

        node_spec_bsdf = nodes.new(type='ShaderNodeBsdfPrincipled')
        node_spec_bsdf.name = "Specular BSDF"
        node_spec_bsdf.location = (400, 0)
        links.new(node_spec_bsdf.outputs['BSDF'], node_output.inputs['Surface'])

        # Diffuse Setup
        node_diffuse = nodes.new(type='ShaderNodeTexImage')
        node_diffuse.name = "Diffuse"
        node_diffuse.location = (-400, 350)
        img_diff = bpy.data.images.load(diffuse_tga_path)
        img_diff.name = diffuse_hash
        img_diff.alpha_mode = 'STRAIGHT'
        node_diffuse.image = img_diff

        if color:
            node_tint = nodes.new(type='ShaderNodeMix')
            node_tint.name = "Tint"
            node_tint.location = (50, 350)
            node_tint.data_type = 'RGBA'
            node_tint.blend_type = 'MULTIPLY'
            node_tint.inputs[0].default_value = 1.0
            node_tint.inputs[7].default_value = [srgb_to_linear(channel) for channel in color] + [1.0]
            links.new(node_diffuse.outputs['Color'], node_tint.inputs[6])
            links.new(node_tint.outputs[2], node_spec_bsdf.inputs['Base Color'])
        else:
            links.new(node_diffuse.outputs['Color'], node_spec_bsdf.inputs['Base Color'])

        links.new(node_diffuse.outputs['Alpha'], node_spec_bsdf.inputs['Alpha'])

        # Specular Setup
        if os.path.exists(specular_tga_path):
            node_spec_tex = nodes.new(type='ShaderNodeTexImage')
            node_spec_tex.name = "Specular"
            node_spec_tex.location = (-400, 0)
            img_spec = bpy.data.images.load(specular_tga_path)
            img_spec.name = specular_hash
            node_spec_tex.image = img_spec
            try:
                node_spec_tex.image.colorspace_settings.name = 'Non-Color'
            except:
                pass

            node_invert_rough = nodes.new(type=invert_type)
            node_invert_rough.location = (50, -50)

            # Blender 4.0's Principled BSDF renamed its specular colour input.
            spec_socket = 'Specular Tint' if bpy.app.version >= (4, 0, 0) else 'Specular'
            links.new(node_spec_tex.outputs['Color'], node_spec_bsdf.inputs[spec_socket])
            links.new(node_spec_tex.outputs['Alpha'], node_invert_rough.inputs['Color'])
            links.new(node_invert_rough.outputs['Color'], node_spec_bsdf.inputs['Roughness'])

        # Normal Setup
        if os.path.exists(normal_tga_path):
            node_norm_tex = nodes.new(type='ShaderNodeTexImage')
            node_norm_tex.name = "Normal"
            node_norm_tex.location = (-400, -350)
            img_norm = bpy.data.images.load(normal_tga_path)
            img_norm.name = normal_hash
            node_norm_tex.image = img_norm
            try:
                node_norm_tex.image.colorspace_settings.name = 'Non-Color'
            except:
                pass

            node_norm_map = nodes.new(type='ShaderNodeNormalMap')
            node_norm_map.location = (50, -350)

            links.new(node_norm_tex.outputs['Color'], node_norm_map.inputs['Color'])
            links.new(node_norm_map.outputs['Normal'], node_spec_bsdf.inputs['Normal'])

        texture_to_material_map[mati_hash] = mat

    if obj.data.materials:
        obj.data.materials[0] = mat
    else:
        obj.data.materials.append(mat)

    log("TRACE", "Texture " + mati_hash + " applied to " + obj.name, "add_textures")


def scene_light(light):
    """A light of the scene in the form NavKit saves it, from that or from NavKitSDKMod's, which has its properties as
    {"name": {"type": ..., "data": ...}}, as an extracted scene does until NavKit saves it."""
    properties = light.get("properties")
    if properties is None:
        return light

    def data(name, default=None):
        value = (properties.get(name) or {}).get("data")
        return default if value is None else value

    def color(value):
        if isinstance(value, str) and value.startswith("#") and len(value) >= 7:
            return {axis: int(value[i:i + 2], 16) / 255 for axis, i in zip(("x", "y", "z"), (1, 3, 5))}
        if isinstance(value, dict):
            return {"x": value.get("r", 1.0), "y": value.get("g", 1.0), "z": value.get("b", 1.0)}
        return {"x": 1.0, "y": 1.0, "z": 1.0}

    far = data("m_vFarAttenuation", {})
    angles = data("m_vAngularAttenuation", {})
    return {
        "id": light.get("id", ""), "name": light.get("name", ""), "transform": light.get("transform") or {},
        "lightType": data("m_eLightType", "LT_OMNI"), "color": color(data("m_diffuseColor")),
        "power": data("m_fDiffusePower", 1.0), "range": max(far.values()) if far else 0.0,
        "coneAngle": math.degrees(2 * angles["y"]) if "y" in angles else 0.0,
        "coneInnerAngle": math.degrees(2 * angles["x"]) if "x" in angles else 0.0,
        "boxSize": data("m_vBoxSize", {}), "visible": data("m_bVisible", True),
    }


def lights_surfaces(light):
    """Whether a light of the scene lights its surfaces: environment lights light reflections."""
    color = light.get("color") or {}
    return (light.get("visible", True) and light.get("power", 0) > 0 and light.get("lightType") != "LT_ENVIRONMENT"
            and any(color.get(channel, 1) > 0 for channel in ("x", "y", "z")))


def light_reference_power(lights):
    """What a light's power is divided by, as NavKit's Rendered view does: the 90th percentile of the lights' powers,
    so that most lights are lit as they look, rather than all of them by the scene's brightest."""
    powers = sorted(light["power"] for light in lights)
    return powers[(len(powers) - 1) * 9 // 10] if powers else 1.0


# A directional light lights only its box. One whose box is at least this wide in metres lights the level, as a sun.
SUN_BOX_SIZE = 1000.0


def load_lights(lights):
    """Adds the scene's lights to a Lights collection. Glacier's lights and Blender's both shine along their -z axis,
    and the .blend is in game coordinates, so a light keeps its entity's world matrix, without its scale. A
    directional light whose box is smaller than a level becomes an area light the size of the box's top, as it lights
    only what is under that."""
    lights_coll = bpy.data.collections.new("Lights")
    bpy.context.scene.collection.children.link(lights_coll)
    reference = light_reference_power(lights) or 1.0
    for light in lights:
        light_type = light.get("lightType", "LT_OMNI")
        transform = light.get("transform") or {}
        axes = [mathutils.Vector([transform.get(axis, {}).get(c, 0.0) for c in ("x", "y", "z")])
                for axis in ("x", "y", "z")]
        scales = [axis.length for axis in axes]
        box = light.get("boxSize") or {}
        box = [box.get(c, 0.0) * scale for c, scale in zip(("x", "y", "z"), scales)]
        if light_type == "LT_DIRECTIONAL":
            blender_type = 'SUN' if min(box) <= 0 or max(box) >= SUN_BOX_SIZE else 'AREA'
        elif light_type in ("LT_SPOT", "LT_SQUARESPOT"):
            blender_type = 'SPOT'
        else:
            blender_type = 'POINT'
        name = light.get("name") or light.get("id") or "Light"
        light_data = bpy.data.lights.new(name=name, type=blender_type)
        color = light.get("color") or {}
        light_data.color = (color.get("x", 1.0), color.get("y", 1.0), color.get("z", 1.0))
        relative = light["power"] / reference
        light_range = light.get("range") or 10.0
        if blender_type == 'SUN':
            light_data.energy = 4.0 * relative
        elif blender_type == 'AREA':
            light_data.shape = 'RECTANGLE'
            light_data.size = box[0]
            light_data.size_y = box[1]
            # As bright on the ground as a sun of the same power.
            light_data.energy = 4.0 * relative * box[0] * box[1]
        else:
            light_data.energy = 10.0 * relative * light_range * light_range
            if hasattr(light_data, "use_custom_distance"):
                light_data.use_custom_distance = True
                light_data.cutoff_distance = light_range
        if blender_type == 'SPOT':
            outer = min(max(light.get("coneAngle") or 90.0, 1.0), 179.0)
            inner = light.get("coneInnerAngle") or 0.0
            light_data.spot_size = math.radians(outer)
            light_data.spot_blend = min(max(1.0 - inner / outer, 0.0), 1.0) if 0 < inner < outer else 0.2
        light_object = bpy.data.objects.new(name=name, object_data=light_data)
        defaults = [mathutils.Vector((1, 0, 0)), mathutils.Vector((0, 1, 0)), mathutils.Vector((0, 0, 1))]
        axes = [axis.normalized() if axis.length > 0 else default for axis, default in zip(axes, defaults)]
        position = mathutils.Vector([transform.get("t", {}).get(c, 0.0) for c in ("x", "y", "z")])
        if blender_type == 'AREA':
            # The top of the box, shining down through it.
            position = position + axes[2] * (box[2] / 2)
        matrix = mathutils.Matrix.Identity(4)
        for column, vector in enumerate(axes + [position]):
            for row in range(3):
                matrix[row][column] = vector[row]
        light_object.matrix_world = matrix
        light_object["navkit_light_type"] = light_type
        light_object["navkit_power"] = light["power"]
        lights_coll.objects.link(light_object)
    log("INFO", "Added the scene's " + str(len(lights)) + " lights.", "glacier2glb")


# 007 First Light's landscapes are ZTerrainEntitys rather than meshes. A terrain is a grid of square chunks, centred on
# its entity. Its TDAT lists, for each chunk, the TDPK of each node of a quadtree, level by level and row by row (y, then
# x), and a node in a TDPK has TERRAIN_NODE_QUADS squares to a side. Both are BIN1 files.
TERRAIN_NODE_QUADS = 128
TERRAIN_HOLE_FLAG = 127  # PhysX's material for a hole, in the flags of a square's first point
TERRAIN_TOLERANCE = 0.05  # metres that the simplified terrain may be off at the points it leaves out
TERRAIN_TILE_SIZE = 256  # metres to a side of the objects a terrain is split into


def transform_matrix(transform):
    """The 4x4 world matrix of a transform of the scene, its x, y and z axes and its translation t."""
    matrix = mathutils.Matrix.Identity(4)
    for column, axis in enumerate(("x", "y", "z", "t")):
        values = (transform or {}).get(axis, {})
        for row, c in enumerate(("x", "y", "z")):
            matrix[row][column] = values.get(c, 1.0 if row == column else 0.0)
    return matrix


ACTORS_COLLECTION = "Actors"
# The start of the names of the actors' objects, by which NavKit leaves them out of the navmesh. It is
# ACTOR_OBJECT_NAME_PREFIX in NavKit.
ACTOR_OBJECT_NAME_PREFIX = "NavKitActor_"


def load_actors(actors, prim_dir, lod_mask, temp_coll, apply_textures, matis, prim_matis, output_dir):
    """The scene's NPCs in a collection of their own: each in a collection named after them, with an arrow where they
    stand and the meshes they are drawn with, in the pose those are modelled in, as the game keeps the bones of its
    characters to itself. A camera sequence is framed on them. Their objects' names start with ACTOR_OBJECT_NAME_PREFIX,
    by which NavKit leaves them out of the navmesh."""
    actors_coll = bpy.data.collections.new(ACTORS_COLLECTION)
    bpy.context.scene.collection.children.link(actors_coll)
    loaded = {}  # (PRIM hash, its materials): its objects, to copy for each actor that wears it
    missing = set()
    for actor in actors:
        name = (actor.get("actorName") or actor.get("name") or actor.get("id") or "Actor")[:63]
        actor_coll = bpy.data.collections.new(name)
        actors_coll.children.link(actor_coll)
        marker = bpy.data.objects.new(ACTOR_OBJECT_NAME_PREFIX + name, None)
        marker.empty_display_type = 'SINGLE_ARROW'
        marker.empty_display_size = 0.5
        marker.matrix_world = transform_matrix(actor.get("transform"))
        for key in ("id", "name", "outfit", "charset", "variation", "alive"):
            if key in actor:
                marker["navkit_actor_" + key] = actor[key]
        actor_coll.objects.link(marker)
        for mesh in actor.get("meshes", []):
            prim_hash = mesh.get("primHash") or ""
            # An outfit can give a PRIM other materials than its own
            mesh_matis = {prim_hash: {"matiHashes": mesh["matiHashes"]}} if mesh.get("matiHashes") else prim_matis
            key = (prim_hash, tuple(mesh.get("matiHashes") or ()))
            if key not in loaded:
                path = os.path.join(prim_dir, prim_hash + ".prim")
                if not prim_hash or not os.path.isfile(path):
                    missing.add(prim_hash)
                    continue
                try:
                    submeshes, material_indices = load_prim(path, lod_mask, temp_coll)
                except (struct.error, OSError, RuntimeError) as err:
                    log("WARNING", "Could not load the actor PRIM " + prim_hash + ": " + str(err), "glacier2glb")
                    missing.add(prim_hash)
                    continue
                for submesh in submeshes:
                    for collection in list(submesh.users_collection):
                        collection.objects.unlink(submesh)
                if apply_textures and prim_hash in mesh_matis:
                    for submesh_i, submesh in enumerate(submeshes):
                        try:
                            add_textures(submesh, matis, prim_hash, output_dir, mesh_matis, submesh_i,
                                         material_indices[submesh_i])
                        except struct.error as err:
                            log("ERROR", "Error adding texture " + str(err), "glacier2glb")
                loaded[key] = submeshes
                objects = submeshes
            else:
                objects = [submesh.copy() for submesh in loaded[key]]
            matrix = transform_matrix(mesh.get("transform") or actor.get("transform"))
            for obj in objects:
                obj.name = ACTOR_OBJECT_NAME_PREFIX + name + " " + (mesh.get("name") or prim_hash)
                obj.matrix_world = matrix
                obj.hide_viewport = False
                obj.hide_render = False
                actor_coll.objects.link(obj)
    missing.discard("")
    if missing:
        log("WARNING", "The PRIMs of " + str(len(missing)) + " actor meshes are missing: " + ", ".join(sorted(missing)),
            "glacier2glb")
    log("INFO", "Added the scene's " + str(len(actors)) + " actors.", "glacier2glb")


def bin1_array(data, offset):
    """The start and end in the file of the TArray at offset."""
    start, end = struct.unpack_from("<QQ", data, offset)
    return 16 + start, 16 + end


def read_terrain_packages(data):
    """The TDPK hashes of the nodes of each chunk of a TDAT."""
    chunks = []
    for chunk in range(*bin1_array(data, 16), 24):
        start, end = bin1_array(data, chunk)
        chunks.append(["%08X%08X" % ids for ids in struct.iter_unpack("<II", data[start:end])])
    return chunks


def read_terrain_nodes(data):
    """Yields the chunk, node index, heights and flags of each node of a TDPK."""
    points = TERRAIN_NODE_QUADS + 1
    for node in range(*bin1_array(data, 16), 0xA8):
        chunk, index = struct.unpack_from("<II", data, node)
        heights_start, heights_end = bin1_array(data, node + 0x18)
        flags_start, flags_end = bin1_array(data, node + 0x48)
        heights = np.frombuffer(data[heights_start:heights_end], dtype="<f4")
        flags = np.frombuffer(data[flags_start:flags_end], dtype=np.uint8)
        if len(heights) == points * points and len(flags) == points * points:
            yield chunk, index, heights.reshape(points, points), flags.reshape(points, points)


def terrain_level(node_count, point_distance, wanted_distance):
    """The level of a chunk's quadtree whose points are wanted_distance apart, its first node and the metres between its
    points. point_distance is the distance in the last level."""
    levels = 1
    while (4 ** (levels + 1) - 1) // 3 <= node_count:
        levels += 1
    level = levels - 1
    distance = point_distance
    while level > 0 and distance < wanted_distance:
        level -= 1
        distance *= 2
    return level, (4 ** level - 1) // 3, distance


def simplify_terrain(heights, holes, tolerance):
    """The triangles (points as row and column) of a square height grid of 2^n squares to a side, as a right-triangulated
    irregular network: a triangle is split at the middle of its longest side while the height there is off by more than
    tolerance, or while it is partly over a hole. A split carries over to the triangle at the other side, so there are no
    cracks. The triangles in holes are left out."""
    size = holes.shape[0]
    error = np.zeros((size + 1, size + 1), dtype=np.float32)
    has_hole, has_ground = holes, ~holes
    half = 1
    while half < size:
        count = size // half

        def around(cells, combine):
            """Combines the four cells around each point of the grid of cells."""
            padded = np.pad(cells, 1)
            return combine(combine(padded[:-1, :-1], padded[1:, :-1]), combine(padded[:-1, 1:], padded[1:, 1:]))

        hole_at, ground_at = around(has_hole, np.logical_or), around(has_ground, np.logical_or)
        below = around(error[half // 2::half, half // 2::half] if half > 1 else
                       np.zeros((count, count), dtype=np.float32), np.maximum)
        points, errors = heights[::half, ::half], error[::half, ::half]
        # The middles of the sides of the cells twice the size, along x and along y, then the cells' centres.
        for rows, cols, first, second in (
                (slice(0, None, 2), slice(1, None, 2), points[::2, :-2:2], points[::2, 2::2]),
                (slice(1, None, 2), slice(0, None, 2), points[:-2:2, ::2], points[2::2, ::2])):
            own = np.abs((first + second) / 2 - points[rows, cols])
            own = np.where(ground_at[rows, cols], np.where(hole_at[rows, cols], np.inf, own), 0)
            errors[rows, cols] = np.maximum(own, below[rows, cols])
        has_hole, has_ground = (
            cells[::2, ::2] | cells[1::2, ::2] | cells[::2, 1::2] | cells[1::2, 1::2] for cells in (has_hole, has_ground))
        corners = points[::2, ::2]
        rising = np.add.outer(np.arange(count // 2), np.arange(count // 2)) % 2 == 0
        own = np.abs(np.where(rising, corners[:-1, :-1] + corners[1:, 1:], corners[:-1, 1:] + corners[1:, :-1]) / 2 -
                     points[1::2, 1::2])
        own = np.where(has_ground, np.where(has_hole, np.inf, own), 0)
        errors[1::2, 1::2] = np.maximum.reduce(
            [own, errors[:-1:2, 1::2], errors[2::2, 1::2], errors[1::2, :-1:2], errors[1::2, 2::2]])
        half *= 2
    # Each triangle's last point is the one at its right angle.
    triangles = np.array([[[0, 0], [size, size], [size, 0]], [[size, size], [0, 0], [0, size]]], dtype=np.int32)
    done = []
    while len(triangles):
        ends = triangles[:, 0] + triangles[:, 1]
        middles = ends // 2
        split = ~(ends % 2).any(axis=1) & (error[middles[:, 0], middles[:, 1]] > tolerance)
        done.append(triangles[~split])
        first, second, corner = triangles[split].transpose(1, 0, 2)
        middle = middles[split]
        triangles = np.concatenate([np.stack([corner, first, middle], 1), np.stack([second, corner, middle], 1)])
    triangles = np.concatenate(done)
    quads = triangles.sum(axis=1) // 3
    return triangles[~holes[quads[:, 0], quads[:, 1]]]


class TerrainTile:
    """A square of a terrain, in its row and column of them, with its points relative to the terrain's entity."""

    def __init__(self, row, column, vertices, triangles, uvs, normals):
        self.row = row
        self.column = column
        self.vertices = vertices
        self.triangles = triangles
        self.uvs = uvs  # over the tile, v along y
        self.normals = normals


def terrain_tiles(terrain, terrain_dir, for_collision, include_circle=None):
    """The TerrainTiles of a terrain of the scene. include_circle is the x, y and radius, from the terrain's entity, to
    leave the rest out of."""
    data_hash = terrain["terrainData"]
    with open(os.path.join(terrain_dir, data_hash + ".TDAT"), "rb") as tdat:
        packages = read_terrain_packages(tdat.read())
    chunks_x, chunks_y = int(terrain["chunksX"]), int(terrain["chunksY"])
    if not packages or len(packages) != chunks_x * chunks_y:
        raise ValueError("it has %d chunks rather than %d by %d" % (len(packages), chunks_x, chunks_y))
    wanted = terrain.get("collisionPointDistance", 0) if for_collision else 0
    level, first_node, distance = terrain_level(
        len(packages[0]), terrain["pointDistance"], wanted or terrain["pointDistance"])
    nodes_to_side = 2 ** level
    chunk_quads = nodes_to_side * TERRAIN_NODE_QUADS
    size = 1
    while size < max(chunks_x, chunks_y) * chunk_quads:
        size *= 2
    heights = np.zeros((size + 1, size + 1), dtype=np.float32)
    holes = np.ones((size, size), dtype=bool)
    missing = set()
    for package in sorted({package for nodes in packages for package in
                           nodes[first_node:first_node + nodes_to_side ** 2]}):
        path = os.path.join(terrain_dir, package + ".TDPK")
        if not os.path.isfile(path):
            missing.add(package)
            continue
        with open(path, "rb") as tdpk:
            package_data = tdpk.read()
        for chunk, index, node_heights, node_flags in read_terrain_nodes(package_data):
            if not first_node <= index < first_node + nodes_to_side ** 2 or chunk >= len(packages):
                continue
            node_row, node_column = divmod(index - first_node, nodes_to_side)
            row = (chunk // chunks_x * nodes_to_side + node_row) * TERRAIN_NODE_QUADS
            column = (chunk % chunks_x * nodes_to_side + node_column) * TERRAIN_NODE_QUADS
            heights[row:row + TERRAIN_NODE_QUADS + 1, column:column + TERRAIN_NODE_QUADS + 1] = node_heights
            holes[row:row + TERRAIN_NODE_QUADS, column:column + TERRAIN_NODE_QUADS] = \
                node_flags[:-1, :-1] == TERRAIN_HOLE_FLAG
    if missing:
        log("ERROR", "Missing TDPKs of terrain " + data_hash + ", so parts of it are missing: " +
            ", ".join(sorted(missing)), "glacier2glb")

    origin_x, origin_y = -chunks_x * chunk_quads * distance / 2, -chunks_y * chunk_quads * distance / 2
    tile_quads = max(1, int(TERRAIN_TILE_SIZE / distance))
    if include_circle is not None:
        # What is far from the include box is left out in squares, as holes are.
        centre_x, centre_y, radius = include_circle
        block = min(size, 32)
        middles = (np.arange(size // block) + 0.5) * block * distance
        away = np.hypot((middles + origin_y - centre_y)[:, None], (middles + origin_x - centre_x)[None, :])
        holes |= np.repeat(np.repeat(away > radius + block * distance, block, axis=0), block, axis=1)
    if holes.all():
        return []
    triangles = simplify_terrain(heights, holes, TERRAIN_TOLERANCE)
    quads = triangles.sum(axis=1) // 3 // tile_quads
    columns_of_tiles = size // tile_quads + 1
    tiles = quads[:, 0] * columns_of_tiles + quads[:, 1]
    order = np.argsort(tiles, kind="stable")
    result = []
    for tile_triangles in np.split(triangles[order], np.flatnonzero(np.diff(tiles[order])) + 1):
        tile_row, tile_column = divmod(
            int((tile_triangles[0].sum(axis=0) // 3 // tile_quads) @ (columns_of_tiles, 1)), columns_of_tiles)
        point_ids = tile_triangles[:, :, 0].astype(np.int64) * (size + 1) + tile_triangles[:, :, 1]
        points, indices = np.unique(point_ids, return_inverse=True)
        rows, columns = np.divmod(points, size + 1)
        vertices = np.stack([columns * distance + origin_x, rows * distance + origin_y, heights[rows, columns]], 1)
        uvs = np.stack([columns / tile_quads - tile_column, rows / tile_quads - tile_row], 1)
        # The ground's slope at the points, from the heights beside them.
        low_rows, high_rows = np.maximum(rows - 1, 0), np.minimum(rows + 1, size)
        low_columns, high_columns = np.maximum(columns - 1, 0), np.minimum(columns + 1, size)
        normals = np.stack([
            (heights[rows, low_columns] - heights[rows, high_columns]) / ((high_columns - low_columns) * distance),
            (heights[low_rows, columns] - heights[high_rows, columns]) / ((high_rows - low_rows) * distance),
            np.ones(len(points))], 1)
        normals /= np.linalg.norm(normals, axis=1, keepdims=True)
        result.append(TerrainTile(tile_row, tile_column, vertices, indices.reshape(-1, 3), uvs, normals))
    return result


def terrain_tile_name(terrain, tile):
    """The name that NavKit gives the texture and material of a tile."""
    return "%s_%d_%d" % (terrain["terrainData"], tile.row, tile.column)


def terrain_tile_material(terrain, tile, texture_dir):
    """The material of a tile: the ground that NavKit painted for it, when it did, or else a plain one."""
    path = os.path.join(texture_dir, terrain_tile_name(terrain, tile) + ".png") if texture_dir else ""
    if not os.path.isfile(path):
        return bpy.data.materials.get("Terrain") or bpy.data.materials.new("Terrain")
    material = bpy.data.materials.new("Terrain_" + terrain_tile_name(terrain, tile))
    use_material_nodes(material)
    shader = next(node for node in material.node_tree.nodes if node.type == "BSDF_PRINCIPLED")
    shader.inputs["Roughness"].default_value = 1.0
    image = material.node_tree.nodes.new("ShaderNodeTexImage")
    image.image = bpy.data.images.load(os.path.abspath(path))
    material.node_tree.links.new(image.outputs["Color"], shader.inputs["Base Color"])
    return material


def load_terrain(terrain, terrain_dir, for_collision, include_sphere=None, texture_dir=None):
    """Adds the objects of a terrain of the scene. include_sphere is the centre and radius to leave the rest out of, and
    texture_dir the folder of the tiles' textures. Returns the number of triangles."""
    axes = terrain["transform"]
    matrix = mathutils.Matrix([[axes[axis][row] for axis in "xyzt"] for row in "xyz"] + [[0, 0, 0, 1]])
    include_circle = None
    if include_sphere is not None:
        centre = matrix.inverted() @ include_sphere[0]
        include_circle = (centre.x, centre.y, include_sphere[1])
    tiles = terrain_tiles(terrain, terrain_dir, for_collision, include_circle)
    if not tiles:
        return 0
    collection = bpy.data.collections.get("Terrain")
    if collection is None:
        collection = bpy.data.collections.new("Terrain")
        (bpy.data.collections.get("Environment") or bpy.context.scene.collection).children.link(collection)
    for tile in tiles:
        mesh = bpy.data.meshes.new(terrain["terrainData"])
        mesh.from_pydata(tile.vertices.tolist(), [], tile.triangles.tolist())
        # With smooth shading the GLB shares the points between the triangles.
        mesh.polygons.foreach_set("use_smooth", np.ones(len(mesh.polygons), dtype=bool))
        # The first row of the image, its top, is the one with the lowest y.
        uvs = np.stack([tile.uvs[:, 0], 1 - tile.uvs[:, 1]], 1)
        mesh.uv_layers.new(name="UVMap").data.foreach_set("uv", uvs[tile.triangles.ravel()].ravel())
        mesh.materials.append(terrain_tile_material(terrain, tile, texture_dir))
        mesh.update()
        obj = bpy.data.objects.new(terrain["terrainData"] + "_" + terrain["id"], mesh)
        obj.matrix_world = matrix
        collection.objects.link(obj)
    return sum(len(tile.triangles) for tile in tiles)


def load_terrains(terrains, terrain_dir, for_collision, include_sphere=None, texture_dir=None):
    for terrain in terrains:
        if not terrain.get("terrainData") or not terrain.get("transform") or not terrain.get("pointDistance"):
            log("WARNING", "Terrain " + terrain.get("name", "") + " has no height data.", "glacier2glb")
            continue
        if for_collision and not terrain.get("hasCollision"):
            log("INFO", "Terrain " + terrain["name"] + " has no collision, so it is not in the ALOC scene mesh.",
                "glacier2glb")
            continue
        try:
            count = load_terrain(terrain, terrain_dir, for_collision, include_sphere, texture_dir)
            log("INFO", "Added terrain " + terrain["name"] + " with " + str(count) + " triangles.", "glacier2glb")
        except (OSError, ValueError, struct.error) as err:
            log("ERROR", "Could not add terrain " + terrain["name"] + ": " + str(err), "glacier2glb")


def get_local_space_bbox_center(obj):
    return 0.125 * sum((mathutils.Vector(ls_corner) for ls_corner in obj.bound_box), mathutils.Vector())


def get_bounding_sphere_data(obj, ws_mat, lsbbox_center=None):
    if lsbbox_center is None:
        lsbbox_center = get_local_space_bbox_center(obj)
    wsbbox_center = ws_mat @ lsbbox_center
    radius = max(
        (mathutils.Vector(ws_mat @ mathutils.Vector(ls_corner)) - wsbbox_center).xy for ls_corner in obj.bound_box)
    return wsbbox_center, radius.length


def create_volume(name, col_name, pos, rot, scale, shape='CUBE'):
    o = bpy.data.objects.new(name, None)
    bpy.data.collections.get(col_name).objects.link(o)
    o.empty_display_type = shape
    o.empty_display_size = 0.5
    o.location = pos
    o.rotation_mode = "QUATERNION"
    o.rotation_quaternion = rot
    o.scale = scale
    o.show_name = True  # Good idea to show names? Or makes viewport too busy?


def create_volume_shape(name, col_name, shape):
    """An extruded polygon volume: its outline, in the entity's local frame, raised by its extrusion height."""
    points = shape.get("points", [])
    height = float(shape.get("extrusionHeight", 0.0))
    verts = [(p["x"], p["y"], p["z"]) for p in points] + [(p["x"], p["y"], p["z"] + height) for p in points]
    count = len(points)
    faces = []
    if count >= 3:
        faces.append(list(range(count - 1, -1, -1)))
        faces.append([count + i for i in range(count)])
        last = count if shape.get("closed", True) else count - 1
        for i in range(last):
            j = (i + 1) % count
            faces.append([i, j, count + j, count + i])
    mesh = bpy.data.meshes.new(name)
    mesh.from_pydata(verts, [], faces)
    mesh.update()
    o = bpy.data.objects.new(name, mesh)
    bpy.data.collections.get(col_name).objects.link(o)
    t = shape["transform"]
    x, y, z, origin = t["x"], t["y"], t["z"], t["t"]
    o.matrix_world = mathutils.Matrix((
        (x["x"], y["x"], z["x"], origin["x"]),
        (x["y"], y["y"], z["y"], origin["y"]),
        (x["z"], y["z"], z["z"], origin["z"]),
        (0.0, 0.0, 0.0, 1.0),
    ))
    o.display_type = 'WIRE'
    o.show_name = True


def load_volume_boxes(json_data, volume_types):
    volume_boxes_coll = bpy.data.collections.new("Volume boxes")
    bpy.context.scene.collection.children.link(volume_boxes_coll)
    log("INFO", "Loading volume boxes for types:", "glacier2glb")
    for volt in volume_types:
        log("INFO", "   " + volt, "glacier2glb")

    for volt in volume_types:
        log("INFO", "Creating " + volt + " collection.", "glacier2glb")
        if volt == "gates":
            if volt not in bpy.data.collections:
                gates_coll = bpy.data.collections.new(volt)
                volume_boxes_coll.children.link(gates_coll)
            else:
                gates_coll = bpy.data.collections.get(volt)
            for vol in json_data[volt]:
                coords = ["w", "x", "y", "z"]
                pos, rot, scale, center = [
                    mathutils.Vector([vol["position"][coord] for coord in coords[1:]]),
                    mathutils.Quaternion([vol["rotation"][coord] for coord in coords]),
                    mathutils.Vector([vol["bboxHalfSize"][coord] for coord in coords[1:]]) * 2,
                    mathutils.Vector([vol["bboxCenter"][coord] for coord in coords[1:]])
                ]
                pos += center
                create_volume(vol["name"], gates_coll.name, pos, rot, scale)
        elif volt == "rooms":
            if volt not in bpy.data.collections:
                rooms_coll = bpy.data.collections.new(volt)
                volume_boxes_coll.children.link(rooms_coll)
            else:
                rooms_coll = bpy.data.collections.get(volt)
            for vol in json_data[volt]:
                coords = ["w", "x", "y", "z"]
                pos, rot = [
                    mathutils.Vector([vol["position"][coord] for coord in coords[1:]]),
                    mathutils.Quaternion([vol["rotation"][coord] for coord in coords]),
                ]
                scale = mathutils.Vector(
                    [vol["roomExtentMax"]["data"][coord] for coord in coords[1:]]) - mathutils.Vector(
                    [vol["roomExtentMin"]["data"][coord] for coord in coords[1:]])
                center = (mathutils.Vector(
                    [vol["roomExtentMax"]["data"][coord] for coord in coords[1:]]) + mathutils.Vector(
                    [vol["roomExtentMin"]["data"][coord] for coord in coords[1:]])) / 2
                pos += center
                create_volume(vol["name"], rooms_coll.name, pos, rot, scale)
        elif volt == "mapLevel":
            log("INFO", "Handling mapLevel: " + volt, "glacier2glb")
            if volt not in bpy.data.collections:
                map_level_coll = bpy.data.collections.new(volt)
                volume_boxes_coll.children.link(map_level_coll)
                log("INFO", "Creating collection: " + volt, "glacier2glb")
            else:
                log("INFO", "Collection " + volt + " already exists", "glacier2glb")
                map_level_coll = bpy.data.collections.get(volt)

            map_level_volume_box_ids = []
            log("INFO", "Getting mapSpaceConfigs.", "glacier2glb")
            for map_space_config in json_data["mapSpaceConfigs"]:
                log("INFO", "Found a mapSpaceConfig with name: " + map_space_config["name"] + " and id: " + map_space_config["id"], "glacier2glb")
                for map_level_volume_box_id in map_space_config["inclusions"]["data"]:
                    map_level_volume_box_ids.append(map_level_volume_box_id)
            for vol in json_data["volumeBoxes"]:
                if vol["id"] in map_level_volume_box_ids:
                    log("INFO", "Found a map level volume with name: " + vol["name"] + " and id: " + vol["id"], "glacier2glb")
                    coords = ["w", "x", "y", "z"]
                    pos, rot, scale = [
                        mathutils.Vector([vol["position"][coord] for coord in coords[1:]]),
                        mathutils.Quaternion([vol["rotation"][coord] for coord in coords]),
                        mathutils.Vector([vol["scale"]["data"][coord] for coord in coords[1:]]),
                    ]
                    create_volume(vol["name"], map_level_coll.name, pos, rot, scale)
        elif volt == "aiArea":
            # Blender collection names are display labels, not entity identities.
            # Different logical parents can have the same name (or be truncated
            # to the same Blender name), so keep their IDs when resolving them.
            parent_collections = {}
            for ai_area_world in json_data["aiAreaWorld"]:
                area_world_coll = bpy.data.collections.new(ai_area_world["name"])
                volume_boxes_coll.children.link(area_world_coll)
                parent_collections[ai_area_world["id"]] = area_world_coll
            # Go through the volumes and prepare the hashmap
            id_to_trigger_volume = {}
            for vol in json_data["volumeBoxes"]:
                id_to_trigger_volume[vol["id"]] = vol
            for vol in json_data["volumeSpheres"]:
                id_to_trigger_volume[vol["id"]] = vol
            id_to_volume_shape = {vol["id"]: vol for vol in json_data.get("volumeShapes", [])}
            for ai_area in json_data[volt]:
                area_coll = bpy.data.collections.new(ai_area["name"])
                prev_coll = area_coll
                for parent_reference in ai_area["logicalParent"]:
                    parent_coll_name, separator, parent_id = parent_reference.rpartition(" (")
                    if separator and parent_id.endswith(")"):
                        parent_id = parent_id[:-1]
                    else:
                        parent_coll_name = parent_reference
                        parent_id = parent_reference
                    parent_coll = parent_collections.get(parent_id)
                    if parent_coll is None:
                        parent_coll = bpy.data.collections.new(parent_coll_name)
                        parent_collections[parent_id] = parent_coll
                    if prev_coll.name not in parent_coll.children:
                        parent_coll.children.link(prev_coll)
                    prev_coll = parent_coll
                for vol_name in ai_area['areaVolumeNames']:
                    id = vol_name.split("(")[1].split(")")[0]  # name ex: VolumeBox_AIArea_02 (729b0d862bef84a2)
                    if id in id_to_volume_shape:
                        create_volume_shape(vol_name, area_coll.name, id_to_volume_shape[id])
                        continue
                    vol = id_to_trigger_volume.get(id)
                    if vol is None:
                        log("WARNING", "AI area " + ai_area["name"] + " uses volume " + vol_name +
                            ", which the scene does not contain; it was left out.", "load_volume_boxes")
                        continue
                    coords = ["w", "x", "y", "z"]
                    pos, rot = [
                        mathutils.Vector([vol["position"][coord] for coord in coords[1:]]),
                        mathutils.Quaternion([vol["rotation"][coord] for coord in coords])
                    ]
                    if "radius" in vol:  # sphere volume
                        try:
                            scale = mathutils.Vector([vol["radius"]["data"] for _ in range(3)])
                        except TypeError:
                            log("WARNING",
                                "Problem reading sphere scale for id: " + id + " value: " + vol["radius"]["data"],
                                "load_volume_boxes")
                            scale = mathutils.Vector([1, 1, 1])
                        create_volume(vol_name, area_coll.name, pos, rot, scale, 'SPHERE')
                    else:  # box volume
                        scale = mathutils.Vector([vol["scale"]["data"][coord] for coord in coords[1:]])
                        create_volume(vol_name, area_coll.name, pos, rot, scale)


def glacier2glb(path_to_nav_json: str, output_path: str, mesh_type: str, lod_mask: str, build_type: str,
                filter_to_include_box: bool, apply_textures: bool, output_to_blend: bool):
    start = timer()
    log("INFO", "Loading scenario.", "glacier2glb")
    log("INFO", "Nav.Json file: " + path_to_nav_json, "glacier2glb")
    f = open(path_to_nav_json, "r")
    data = json.loads(f.read())
    f.close()
    transforms = {}
    room_collections = {}
    room_folder_collections = {}
    mesh_room_collections = {}
    room_color_index = 0
    room_folder_color_index = 0

    temp_coll = bpy.data.collections.new("Temporary")
    bpy.context.scene.collection.children.link(temp_coll)

    if output_to_blend:
        load_volume_boxes(data, ["gates", "rooms", "aiArea", "mapLevel"])

    # Get the "pathfinding include" box
    pf_include_box_info = None
    pf_box_bounding_sphere_center = None
    pf_box_bounding_sphere_radius = None
    sapienza_include_box_id = "48b22d0153942122"
    for pf_box in data['pfBoxes']:
        if pf_box["type"]["data"] == "PFBT_INCLUDE_MESH_COLLISION" or pf_box["id"] == sapienza_include_box_id:
            coords = ["w", "x", "y", "z"]
            pf_include_box_info = [
                mathutils.Vector([pf_box["position"][coord] for coord in coords[1:]]),
                mathutils.Quaternion([pf_box["rotation"][coord] for coord in coords]),
                mathutils.Vector([pf_box["scale"]["data"][coord] for coord in coords[1:]]),
            ]
            break
    if filter_to_include_box and pf_include_box_info is not None:
        bpy.ops.mesh.primitive_cube_add(size=1)
        box = bpy.context.active_object
        box.location = pf_include_box_info[0]
        box.rotation_mode = "QUATERNION"
        box.rotation_quaternion = pf_include_box_info[1]
        box.scale = pf_include_box_info[2]
        bpy.context.view_layer.update()
        pf_box_bounding_sphere_center, pf_box_bounding_sphere_radius = get_bounding_sphere_data(box, box.matrix_world)
        box.select_set(True)
        bpy.context.view_layer.objects.active = box
        bpy.ops.object.delete(use_global=False)

    geo_node_name = "HitmanMapNode"
    if build_type == "instance":
        # link the geonode
        filepath = os.path.join(os.path.dirname(os.path.abspath(__file__)), "res.blend")
        log("DEBUG", "Loading geometry node from the resource blend file: " + filepath, "glacier2glb")
        with bpy.data.libraries.load(filepath, link=True) as (data_from, data_to):
            if geo_node_name in data_from.node_groups:
                data_to.node_groups.append(geo_node_name)
            else:
                log("ERROR", "=========================== Error Loading the resource blend file ================",
                    "glacier2glb")
                assert 0
    output_dir = os.path.abspath(os.path.dirname(output_path))
    matis = {}
    prim_matis = {}
    shading_mat_name = "HitmanTextureNode"
    if apply_textures:
        matis_list = data['matis']
        for mati in matis_list:
            matis[mati["hash"]] = mati
        if data.get("game") == "KNT":
            matis.update(load_navkit_materials(output_dir, KNT_TEXTURES_FOLDER))
        elif data.get("game", "HM3") == "HM3":
            matis.update(load_navkit_materials(output_dir, HM3_TEXTURES_FOLDER))
        prim_matis_list = data['primMatis']
        for prim_mati in prim_matis_list:
            prim_matis[prim_mati["primHash"]] = prim_mati
        # link the shading node
        filepath = os.path.join(os.path.dirname(os.path.abspath(__file__)), "res.blend")
        with bpy.data.libraries.load(filepath, link=False) as (data_from, data_to):
            log("DEBUG", "Loading shading material from the resource blend file: " + filepath, "glacier2glb")
            if shading_mat_name in data_from.materials:
                data_to.materials.append(shading_mat_name)
            else:
                log("WARNING", "Shading material " + shading_mat_name + " not found in res.blend", "glacier2glb")
    # The scene's own lights light a .blend's Rendered view; without them, one sun lights the textured scene.
    scene_lights = [light for light in map(scene_light, data.get('lights', [])) if lights_surfaces(light)] \
        if output_to_blend else []
    if scene_lights:
        load_lights(scene_lights)
    elif apply_textures:
        log("DEBUG", "Adding light", "glacier2glb")

        light_data = bpy.data.lights.new(name="Sun", type='SUN')
        light_object = bpy.data.objects.new(name="Sun", object_data=light_data)
        bpy.context.collection.objects.link(light_object)

        light_data.energy = 2.5
        light_data.angle = math.radians(180)
        light_object.rotation_euler = (0, 0, 0)
    root_coll = bpy.data.collections.get("Collection")
    if root_coll:
        root_coll.name = "Environment"
    else:
        root_coll = bpy.data.collections.new("Environment")
        bpy.context.scene.collection.children.link(root_coll)


    # Water surfaces, by mesh hash. In an ALOC build they still come from their PRIMs (NavKit extracts those), as
    # water seldom has collision. ZPrimitiveProxyEntity meshes have no PRIM; scenes of NavKitSDKMod before v1.11.1 have a
    # <TBLU> reference in its place.
    water_hashes = set()
    water_prim_hashes = set()
    meshes_without_aloc = 0
    meshes_without_prim = 0
    hidden_meshes = 0
    for hash_and_entity in data['meshes']:
        is_water = bool(hash_and_entity.get('isWater'))
        prim_hash = hash_and_entity.get('primHash') or ""
        if prim_hash.startswith("<"):
            prim_hash = ""
        # The scene has the meshes without collision too, for the brick export and PRIM scene meshes. An ALOC scene
        # mesh is the scene's collision, so it leaves them out, but for water.
        if mesh_type == "ALOC" and not is_water and not has_aloc(hash_and_entity):
            meshes_without_aloc += 1
            continue
        if mesh_type == "PRIM" and not prim_hash:
            meshes_without_prim += 1
            continue
        # A PRIM scene mesh is what the game draws, so it leaves out what the level hides, such as planes of light and
        # placeholder boxes. A Hitman: Absolution scene mesh is made of PRIMs for its collision, which these can have.
        if mesh_type == "PRIM" and not is_water and data.get("game") != "HMA" and not hash_and_entity.get('visible', True):
            hidden_meshes += 1
            continue
        # A Hitman: Absolution scene has every mesh, and says which have collision.
        if not hash_and_entity.get('hasCollision', True):
            continue
        if is_water and mesh_type == "ALOC" and prim_hash:
            mesh_hash = prim_hash
            water_prim_hashes.add(mesh_hash)
        elif mesh_type == "ALOC":
            mesh_hash = hash_and_entity['alocHash']
        else:
            mesh_hash = prim_hash
        if is_water:
            water_hashes.add(mesh_hash)

        room_folder_name = hash_and_entity["roomFolderName"][:63] if hash_and_entity["roomFolderName"] else "Default"
        if room_folder_name not in room_folder_collections:
            coll = bpy.data.collections.new(room_folder_name)
            root_coll.children.link(coll)
            coll.color_tag = "COLOR_0" + str(room_folder_color_index % 8 + 1)
            room_folder_color_index += 1
            log("DEBUG", "Adding new collection for room folder name: " + room_folder_name, "glacier2glb")
            room_folder_collections[room_folder_name] = coll

        room_folder_coll = room_folder_collections[room_folder_name]

        room_name = hash_and_entity["roomName"][:63] if hash_and_entity["roomName"] else "Default"
        room_collection_key = (room_folder_name, room_name)
        if room_collection_key not in room_collections:
            coll = bpy.data.collections.new(room_name)
            room_folder_coll.children.link(coll)
            coll.color_tag = "COLOR_0" + str(room_color_index % 8 + 1)
            room_color_index += 1
            log("DEBUG", "Adding new collection for room name: " + room_name, "glacier2glb")
            room_collections[room_collection_key] = coll

        entity = hash_and_entity['entity']
        transform = {"position": entity["position"], "rotate": entity["rotation"],
                     "scale": entity["scale"]["data"], "id": entity["id"]}

        if mesh_hash not in transforms:
            transforms[mesh_hash] = []
            mesh_room_collections[mesh_hash] = []
        transforms[mesh_hash].append(transform)
        mesh_room_collections[mesh_hash].append(room_collections[room_collection_key])
    if meshes_without_aloc:
        log("INFO", str(meshes_without_aloc) + " meshes have no ALOC, so they are not in the ALOC scene mesh.",
            "glacier2glb")
    if meshes_without_prim:
        log("INFO", str(meshes_without_prim) + " meshes are only collision, so they are not in the PRIM scene mesh.",
            "glacier2glb")
    if hidden_meshes:
        log("INFO", str(hidden_meshes) + " meshes are hidden in the level, so they are not in the PRIM scene mesh.",
            "glacier2glb")
    path_to_aloc_or_prim_dir = os.path.join(output_dir, mesh_type.lower())
    log("INFO", "Path to " + mesh_type.lower() + " dir:" + path_to_aloc_or_prim_dir, "glacier2glb")
    file_list = sorted(os.listdir(path_to_aloc_or_prim_dir))
    # Hitman: Absolution's PRIMs and ALOCs are in other formats, so NavKit converts them to GLBs, in the prim or aloc
    # folder.
    is_absolution = data.get("game") == "HMA"
    if is_absolution:
        log("INFO", "Building the scene of Hitman: Absolution from the GLBs of its " + mesh_type + "s.", "glacier2glb")
    mesh_file_extension = "glb" if is_absolution else mesh_type.lower()
    mesh_file_type = "GLB" if is_absolution else mesh_type
    # (file name, folder, ALOC, PRIM or GLB) of each mesh file to load.
    mesh_files = [(item, path_to_aloc_or_prim_dir, mesh_file_type) for item in file_list
                  if item.lower().endswith('.' + mesh_file_extension)]
    path_to_prim_dir = os.path.join(output_dir, "prim")
    if water_prim_hashes and os.path.isdir(path_to_prim_dir):
        mesh_files += [(item, path_to_prim_dir, "PRIM") for item in sorted(os.listdir(path_to_prim_dir))
                       if item.lower().endswith(".prim") and item[:-5] in water_prim_hashes]
    if water_hashes:
        log("INFO", "Water mesh count: " + str(len(water_hashes)), "glacier2glb")

    excluded_collision_types = [
        # PhysicsCollisionType.NONE,
        # PhysicsCollisionType.RIGIDBODY,
        # PhysicsCollisionType.KINEMATIC_LINKED,
        # PhysicsCollisionType.SHATTER_LINKED
    ]
    excluded_mesh_hashes = [
        # "00C47B7553348F32"
    ]
    mesh_count = 0
    meshes_in_scenario_count = 0
    processed_mesh_hashes = []
    for aloc_or_prim_filename, _, _ in mesh_files:
        mesh_hash = os.path.splitext(aloc_or_prim_filename)[0]
        if mesh_hash in transforms:
            meshes_in_scenario_count += 1
            mesh_count += len(transforms[mesh_hash])
            processed_mesh_hashes.append(mesh_hash)

    mesh_i = 0
    current_mesh_in_scene_index = 0
    error_alocs = []
    log("INFO", mesh_type + " count: " + str(meshes_in_scenario_count), "glacier2glb")
    log("INFO", "Mesh count: " + str(mesh_count), "glacier2glb")
    # Progress is logged about every tenth of the meshes, in round hundreds once that is 100 or more.
    log_step = meshes_in_scenario_count / 10
    log_threshold = max(1, int(round(log_step, -2)) if log_step >= 100 else math.ceil(log_step))
    for aloc_or_prim_filename, mesh_file_dir, mesh_file_type in mesh_files:
        mesh_hash = os.path.splitext(aloc_or_prim_filename)[0]
        if mesh_hash not in transforms:
            continue
        current_mesh_in_scene_index += 1
        if mesh_hash in excluded_mesh_hashes:
            log("DEBUG", "Skipping " + mesh_type + " file " + mesh_hash, mesh_hash)
            mesh_i += len(transforms[mesh_hash])
            continue
        aloc_or_prim_path = os.path.join(mesh_file_dir, aloc_or_prim_filename)

        log("DEBUG", "Loading " + mesh_type + ": " + mesh_hash, "glacier2glb")
        if current_mesh_in_scene_index % log_threshold == 0:
            log("INFO", "Loaded " + str(current_mesh_in_scene_index) + " " + mesh_type + "s...", "glacier2glb")
        collision_type = None
        material_indices = []
        try:
            if mesh_file_type == "ALOC":
                aloc, submeshes = load_aloc(aloc_or_prim_path, temp_coll)
                if aloc == -2:
                    log("ERROR", "=========================== Problem Loading " + mesh_type + ": " + str(
                        mesh_hash) + " ================", "glacier2glb")
                    error_alocs.append(mesh_hash)
                    continue
                if aloc == -1:
                    log("ERROR", "=========================== Problem Loading " + mesh_type + ": " + str(
                        mesh_hash) + " ================", "glacier2glb")
                    error_alocs.append(mesh_hash)
                    continue
                collision_type = aloc.collision_type
            elif mesh_file_type == "GLB":
                submeshes = load_glb(aloc_or_prim_path, lod_mask, temp_coll)
            else:
                submeshes, material_indices = load_prim(aloc_or_prim_path, lod_mask, temp_coll)
        except (struct.error, OSError, RuntimeError) as err:
            error_alocs.append("Problem Loading " + mesh_type + ": " + str(mesh_hash) + " Exception: " + str(err))
            log("ERROR", "=========================== Problem Loading " + mesh_type + ": " + str(
                mesh_hash) + " Exception: " + str(err) + " ================", "glacier2glb")
            continue
        mesh_transforms = transforms[mesh_hash]
        mesh_instance_count = len(mesh_transforms)
        if collision_type == PhysicsCollisionType.RIGIDBODY:
            for mesh_index in range(0, mesh_instance_count):
                log("DEBUG", "Skipping RigidBody " + mesh_type + " [" + str(current_mesh_in_scene_index) + "/" + str(
                    meshes_in_scenario_count) + "]: " + mesh_hash + " #" + str(mesh_index) + " Mesh: [" + str(
                    mesh_i + 1) + "/" + str(mesh_count) + "]", "glacier2glb")
                mesh_i += 1
            continue
        if len(submeshes) == 0:
            log("TRACE", "No submeshes for " + str(mesh_hash), "glacier2glb")
            mesh_i += len(transforms[mesh_hash])
            continue
        if not submeshes:
            log("WARNING", "-------------------- Error Loading " + mesh_type + ":" + mesh_hash + " ----------------------",
                "glacier2glb")
            mesh_i += len(transforms[mesh_hash])
            continue
        if collision_type in excluded_collision_types:
            log("TRACE",
                "Skipping Non-collidable " + mesh_type + ": " + mesh_hash + " with collision type: " + str(
                    collision_type), "glacier2glb")
            mesh_i += len(transforms[mesh_hash])
            continue
        is_water = mesh_hash in water_hashes
        if is_water:
            log("DEBUG", "Marking water mesh: " + mesh_hash, "glacier2glb")
            for submesh in submeshes:
                apply_water_material(submesh)
        if build_type == "instance":
            # different instances transforms
            mesh_positions = [mathutils.Vector(
                (transforms[mesh_hash][i]["position"]["x"], transforms[mesh_hash][i]["position"]["y"],
                 transforms[mesh_hash][i]["position"]["z"])) for i in range(mesh_instance_count)]
            mesh_rotations = [mathutils.Quaternion(
                (transforms[mesh_hash][i]["rotate"]["w"], transforms[mesh_hash][i]["rotate"]["x"],
                 transforms[mesh_hash][i]["rotate"]["y"], transforms[mesh_hash][i]["rotate"]["z"])).to_euler() for i in
                              range(mesh_instance_count)]
            mesh_scales = [mathutils.Vector(
                (transforms[mesh_hash][i]["scale"]["x"], transforms[mesh_hash][i]["scale"]["y"],
                 transforms[mesh_hash][i]["scale"]["z"])) for i in range(mesh_instance_count)]
            for submesh_i, submesh in enumerate(submeshes):
                culled_indices = set()
                # basic culling prepass using bounding spheres
                if filter_to_include_box and pf_box_bounding_sphere_center is not None:
                    lsbbox_center = get_local_space_bbox_center(submesh)
                    for u, (pos, rot, scale) in enumerate(zip(mesh_positions, mesh_rotations, mesh_scales)):
                        inst_mat = mathutils.Matrix.LocRotScale(pos, rot, scale)
                        instance_bbox_center, instance_bbox_radius = get_bounding_sphere_data(submesh, inst_mat,
                                                                                              lsbbox_center)
                        threshold = (instance_bbox_radius + pf_box_bounding_sphere_radius)
                        if (
                                instance_bbox_center - pf_box_bounding_sphere_center).length_squared > threshold * threshold:
                            culled_indices.add(u)

                room_instances = []
                for mesh_index in range(mesh_instance_count):
                    if mesh_index in culled_indices:
                        continue
                    room_collection = mesh_room_collections[mesh_hash][mesh_index]
                    room_group = next(
                        (group for group in room_instances if group[0] is room_collection), None)
                    if room_group is None:
                        room_group = (room_collection, [])
                        room_instances.append(room_group)
                    room_group[1].append(mesh_index)

                if not room_instances:
                    # Every instance is outside the include box. Without a placement object nothing removes this
                    # source object before saving, and GLB export ignores hide_viewport, so it would show up at the
                    # origin.
                    bpy.data.objects.remove(submesh, do_unlink=True)
                    continue

                for room_collection, instance_indices in room_instances:
                    positions = [mesh_positions[i] for i in instance_indices]
                    rotations = [mesh_rotations[i] for i in instance_indices]
                    scales = [mesh_scales[i] for i in instance_indices]

                    # Create a placement mesh for this room's instances.
                    mesh = bpy.data.meshes.new(mesh_hash + "_placement")
                    mesh.from_pydata(positions, [], [])
                    attr = mesh.attributes.new(name="rotation", type='FLOAT_VECTOR', domain='POINT')
                    for mesh_index, rotation in enumerate(rotations):
                        attr.data[mesh_index].vector = rotation
                    attr = mesh.attributes.new(name="scale", type='FLOAT_VECTOR', domain='POINT')
                    for mesh_index, scale in enumerate(scales):
                        attr.data[mesh_index].vector = scale

                    mesh.update()
                    attr_obj = bpy.data.objects.new(mesh_hash + "_placement", mesh)
                    # The GLB export makes an object per point, named like a copy build's, from these.
                    attr_obj[PLACEMENT_MESH_HASH] = mesh_hash
                    attr_obj[PLACEMENT_ENTITY_IDS] = ",".join(
                        transforms[mesh_hash][i]["id"] for i in instance_indices)
                    room_collection.objects.link(attr_obj)

                    modifier = attr_obj.modifiers.new(name="GeometryNodes", type='NODES')
                    modifier.node_group = bpy.data.node_groups[geo_node_name]
                    modifier["Socket_2"] = submesh
                    modifier["Socket_3"] = "rotation"
                    modifier["Socket_4"] = "scale"

                # The source stays at the origin, where nothing in the scene is: it shows only through its placements.
                submesh.hide_viewport = True
                submesh.hide_render = True

                if mesh_type == "PRIM" and apply_textures and mesh_hash in prim_matis and not is_water:
                    log("TRACE", "Adding texture", "glacier2glb")
                    try:
                        add_textures(submesh, matis, mesh_hash, output_dir, prim_matis, submesh_i, material_indices[submesh_i])
                    except struct.error as err:
                        log("ERROR", "Error adding texture " + str(err), "glacier2glb")
        else:
            current_submesh = None
            mesh_positions = [mathutils.Vector(
                (transforms[mesh_hash][mesh_index]["position"]["x"], transforms[mesh_hash][mesh_index]["position"]["y"],
                 transforms[mesh_hash][mesh_index]["position"]["z"])) for mesh_index in range(mesh_instance_count)]
            mesh_rotations = [mathutils.Quaternion(
                (transforms[mesh_hash][i]["rotate"]["w"], transforms[mesh_hash][i]["rotate"]["x"],
                 transforms[mesh_hash][i]["rotate"]["y"], transforms[mesh_hash][i]["rotate"]["z"])) for i in
                              range(mesh_instance_count)]
            mesh_scales = [mathutils.Vector(
                (transforms[mesh_hash][i]["scale"]["x"], transforms[mesh_hash][i]["scale"]["y"],
                 transforms[mesh_hash][i]["scale"]["z"])) for i in range(mesh_instance_count)]
            submesh_count = len(submeshes)
            positions = []
            rotations = []
            scales = []
            for submesh_instance_index in range(submesh_count):
                submesh = submeshes[submesh_instance_index]
                culled_indices = set()
                # basic culling prepass using bounding spheres
                if filter_to_include_box and pf_box_bounding_sphere_center is not None:
                    lsbbox_center = get_local_space_bbox_center(submesh)
                    for u, (pos, rot, scale) in enumerate(zip(mesh_positions, mesh_rotations, mesh_scales)):
                        inst_mat = mathutils.Matrix.LocRotScale(pos, rot, scale)
                        instance_bbox_center, instance_bbox_radius = get_bounding_sphere_data(submesh, inst_mat,
                                                                                              lsbbox_center)
                        threshold = (instance_bbox_radius + pf_box_bounding_sphere_radius)
                        if (
                                instance_bbox_center - pf_box_bounding_sphere_center).length_squared > threshold * threshold:
                            culled_indices.add(u)

                positions.append([mesh_positions[u] for u in range(mesh_instance_count) if u not in culled_indices])
                rotations.append([mesh_rotations[u] for u in range(mesh_instance_count) if u not in culled_indices])
                scales.append([mesh_scales[u] for u in range(mesh_instance_count) if u not in culled_indices])
            unlinked = [False for _ in range(submesh_count)]
            for mesh_index in range(mesh_instance_count):
                room_collection = mesh_room_collections[mesh_hash][mesh_index]
                mesh_instance_id = transforms[mesh_hash][mesh_index]["id"]
                log("DEBUG", "Transforming " + mesh_type + " [" + str(current_mesh_in_scene_index) + "/" + str(
                    meshes_in_scenario_count) + "]: " + mesh_hash + " #" + str(mesh_index) + " Mesh: [" + str(
                    mesh_i + 1) + "/" + str(mesh_count) + "] Room name: " + room_collection.name, "glacier2glb")
                mesh_i += 1
                log("TRACE", "Total submeshes: " + str(submesh_count), "glacier2glb")
                for submesh_instance_index in range(submesh_count):
                    submesh = submeshes[submesh_instance_index]
                    if not unlinked[submesh_instance_index]:
                        for collection in list(submesh.users_collection):
                            collection.objects.unlink(submesh)
                        unlinked[submesh_instance_index] = True
                    if mesh_index >= len(positions[submesh_instance_index]):
                        continue
                    if current_submesh is None:
                        current_submesh = submesh
                    else:
                        current_submesh = submesh.copy()
                    room_collection.objects.link(current_submesh)
                    current_submesh.name = mesh_hash + "_" + mesh_instance_id
                    current_submesh.select_set(True)
                    current_submesh.scale = mathutils.Vector(
                        (scales[submesh_instance_index][mesh_index][0], scales[submesh_instance_index][mesh_index][1],
                         scales[submesh_instance_index][mesh_index][2]))
                    current_submesh.rotation_mode = 'QUATERNION'
                    current_submesh.rotation_quaternion = (rotations[submesh_instance_index][mesh_index][0],
                                                           rotations[submesh_instance_index][mesh_index][1],
                                                           rotations[submesh_instance_index][mesh_index][2],
                                                           rotations[submesh_instance_index][mesh_index][3])
                    current_submesh.location = mathutils.Vector((positions[submesh_instance_index][mesh_index][0],
                                                                 positions[submesh_instance_index][mesh_index][1],
                                                                 positions[submesh_instance_index][mesh_index][2]))

                    if mesh_type == "PRIM" and apply_textures and not is_water:
                        try:
                            add_textures(current_submesh, matis, mesh_hash, output_dir, prim_matis, submesh_instance_index, material_indices[submesh_instance_index])
                        except struct.error as err:
                            log("ERROR", "Error adding texture " + str(err), "glacier2glb")
                    if current_submesh:
                        current_submesh.select_set(False)

    # Rooms whose meshes were all culled, missing or excluded are left empty, and so are folders of such rooms.
    for room_coll in room_collections.values():
        if not room_coll.objects and not room_coll.children:
            bpy.data.collections.remove(room_coll)
    for room_folder_coll in room_folder_collections.values():
        if not room_folder_coll.objects and not room_folder_coll.children:
            bpy.data.collections.remove(room_folder_coll)

    if data.get("terrains"):
        load_terrains(data["terrains"], os.path.join(output_dir, "terrain"), mesh_type == "ALOC",
                      (pf_box_bounding_sphere_center, pf_box_bounding_sphere_radius)
                      if filter_to_include_box and pf_box_bounding_sphere_center is not None else None,
                      os.path.join(output_dir, KNT_TEXTURES_FOLDER) if apply_textures else None)

    if data.get("actors"):
        load_actors(data["actors"], os.path.join(output_dir, "prim"), lod_mask, temp_coll, apply_textures, matis,
                    prim_matis, output_dir)

    missing_mesh_hashes = transforms.keys() - processed_mesh_hashes
    if len(missing_mesh_hashes) > 0:
        for missing_mesh_hash in missing_mesh_hashes:
            log("ERROR", "Missing one or more Meshes. Missing Mesh hashes:", "glacier2glb")
            log("ERROR", "Missing Mesh: " + missing_mesh_hash, "glacier2glb")

    end = timer()
    if len(error_alocs) > 0:
        log("ERROR", "Problem loading one or more ALOCs. ALOC hashes with problems:", "glacier2glb")
        for error_aloc in error_alocs:
            log("ERROR", "Problem loading ALOC: " + error_aloc, "glacier2glb")
    log("INFO", "Finished loading scenario in " + str(end - start) + " seconds.", "glacier2glb")

    if output_path.endswith('.both') or output_path.endswith('.bothWithGfx'):
        save_blend_file(output_path[:-4] + "blend")
        save_glb_file(output_path[:-4] + "glb")
    elif output_path.endswith('.blend'):
        save_blend_file(output_path)
    else:
        save_glb_file(output_path)
    return 0


def add_textures(obj, matis, mesh_hash, output_dir, prim_matis, submesh_i, material_i):
    log("TRACE", "Adding texture to prim hash: " + mesh_hash, "add_textures")
    log("TRACE", "Prim Mati: " + str(prim_matis[mesh_hash]), "add_textures")
    log("TRACE", "Mati hashes: " + str(prim_matis[mesh_hash]["matiHashes"]), "add_textures")
    log("TRACE", "Prim Submesh index: " + str(submesh_i), "add_texturess")
    log("TRACE", "Material index: " + str(material_i), "add_texturess")
    if material_i >= len(prim_matis[mesh_hash]["matiHashes"]):
        log("ERROR", "Prim index out of range: " + str(material_i), "add_textures")
        return
    log("TRACE", "Mati hash: " + str(prim_matis[mesh_hash]["matiHashes"][material_i]), "add_texturess")
    mati_hash = prim_matis[mesh_hash]["matiHashes"][material_i]
    if mati_hash not in matis:
        log("ERROR", "Mati hash not found in matis: " + mati_hash, "add_textures")
        return
    mati = matis[mati_hash]
    log("TRACE", "Diffuse hash: " + mati["diffuse"], "add_textures")
    diffuse_hash = mati["diffuse"]
    normal_hash = mati["normal"]
    specular_hash = mati["specular"]
    path_to_tga_dir = os.path.join(output_dir, mati.get("folder", "tga"))
    if not diffuse_hash and "folder" in mati:
        return  # a material without a texture, such as plain glass
    add_texture(obj, path_to_tga_dir, mati_hash, diffuse_hash, normal_hash, specular_hash,
                mati.get("extension", ".TGA"), mati.get("color"))


# The PRIM conversions NavKit can make, as (source game, target game), by NavKit's game names: HM3 (HITMAN World of
# Assassination), KNT (007 First Light) and HMA (Hitman: Absolution).
PRIM_CONVERSIONS = {("KNT", "HM3"), ("HMA", "HM3")}


# How Hitman: Absolution's PRIMs keep what NavKit reads of them, in a 32-bit layout. The layout is adapted from
# HitmanAbsolutionEditor (https://github.com/pavledev/HitmanAbsolutionEditor, src/Resources/RenderPrimitive.cpp and
# include/Glacier/RenderPrimitive), by pavledev, licensed under the GNU General Public License v3.0.
ABSOLUTION_HIGH_RESOLUTION = 0x200
ABSOLUTION_LINKED = 1
ABSOLUTION_WEIGHTED = 2
ABSOLUTION_STANDARD_UV4 = 5


class AbsolutionMesh:
    """A mesh of a Hitman: Absolution PRIM: its LOD mask, material and flags, and, in NumPy arrays with a row for each,
    the positions, normals, tangents, bitangents and UV coordinates (vertices, channels, 2) of its vertices, and its
    triangles."""

    def __init__(self, data, offset, high_resolution):
        self.sub_type, self.properties, self.lod_mask = struct.unpack_from("<3B", data, offset + 4)
        self.material_id, = struct.unpack_from("<H", data, offset + 10)
        sub_mesh_table, = struct.unpack_from("<I", data, offset + 44)
        scales = struct.unpack_from("<12f", data, offset + 56)
        position_scale, position_bias = np.array(scales[:3]), np.array(scales[4:7])
        uv_scale, uv_bias = np.array(scales[8:10]), np.array(scales[10:12])
        sub_mesh, = struct.unpack_from("<I", data, sub_mesh_table)
        vertex_count, vertices, index_count, indices = struct.unpack_from("<4I", data, sub_mesh + 44)
        # The number of UV channels is 0 in some PRIMs that have UV coordinates.
        uv_channels = max(data[sub_mesh + 66], 1)
        position_type = ("position", "<f4", 3) if high_resolution else ("position", "<i2", 4)
        uv_type = ("uv", "<i2", (uv_channels, 2))
        if self.sub_type in (ABSOLUTION_LINKED, ABSOLUTION_WEIGHTED):
            # The positions, then the bone weights of a weighted mesh, then the rest.
            positions = np.frombuffer(data, np.dtype([position_type]), vertex_count, vertices)
            vertices += positions.nbytes
            if self.sub_type == ABSOLUTION_WEIGHTED:
                self.read_bones(data, offset, vertex_count, vertices)
                vertices += 8 * vertex_count
            rest = np.frombuffer(data, np.dtype([("normal", "u1", 4), ("tangent", "u1", 4), ("bitangent", "u1", 4),
                                                 uv_type, ("color", "u1", 4)]), vertex_count, vertices)
        else:
            rest = np.frombuffer(data, np.dtype([position_type, ("normal", "u1", 4), ("color", "u1", 4),
                                                 ("tangent", "u1", 4), ("bitangent", "u1", 4), uv_type]),
                                 vertex_count, vertices)
            positions = rest
        self.positions = positions["position"][:, :3].astype(np.float64)
        if not high_resolution:
            self.positions = self.positions / 32767 * position_scale + position_bias
        self.normals, self.tangents, self.bitangents = (
            rest[name].astype(np.float64) * 2 / 255 - 1 for name in ("normal", "tangent", "bitangent"))
        self.uvs = rest["uv"] / 32767 * uv_scale + uv_bias
        self.triangles = np.frombuffer(data, "<u2", index_count // 3 * 3, indices).reshape(-1, 3)
        if self.triangles.size and self.triangles.max() >= vertex_count:
            raise ValueError("a mesh has an index past its vertices")


    def read_bones(self, data, offset, vertex_count, vertices):
        """The four bones, of the rig, and weights of each vertex. The vertices have bones of the mesh's own, times 3,
        which its bone info, after the mesh, maps to from those of the rig."""
        skin = np.frombuffer(data, np.dtype([("weights", "u1", 4), ("bones", "u1", 4)]), vertex_count, vertices)
        bone_info, = struct.unpack_from("<I", data, offset + 116)
        remap = np.frombuffer(data, np.uint8, 255, bone_info + 4)
        rig_bones = np.zeros(256, dtype=np.int64)
        used = np.flatnonzero(remap != 255)
        rig_bones[remap[used]] = used
        self.weights = skin["weights"] / 255
        self.bones = rig_bones[skin["bones"] // 3]
        if np.any(self.weights[~np.isin(skin["bones"] // 3, remap[used])] > 0):
            raise ValueError("a vertex follows a bone that its mesh doesn't have")


def read_absolution_prim(path):
    """The meshes of the Hitman: Absolution PRIM at @p path, and the index of its bone rig in its references."""
    with open(os.fsencode(path), "rb") as file:
        data = file.read()
    header, = struct.unpack_from("<I", data, 0)
    if struct.unpack_from("<H", data, header + 2)[0] != 1:
        raise ValueError("it is not a Hitman: Absolution PRIM")
    flags, = struct.unpack_from("<I", data, header + 4)
    rig, object_count, object_table = struct.unpack_from("<3I", data, header + 8)
    meshes = []
    for offset in struct.unpack_from("<%dI" % object_count, data, object_table):
        # The others are no meshes, such as speed trees.
        if struct.unpack_from("<H", data, offset + 2)[0] == 2 and data[offset + 4] <= ABSOLUTION_STANDARD_UV4:
            mesh = AbsolutionMesh(data, offset, bool(flags & ABSOLUTION_HIGH_RESOLUTION))
            if len(mesh.triangles) > 0:
                meshes.append(mesh)
    return meshes, rig


# The flags of the header of HITMAN 3's weighted PRIMs: it has bones and frames, is weighted, and uses its bounds.
HM3_WEIGHTED_FLAGS = 0b100001011


def absolution_prim(path, fit=None):
    """The RenderPrimitive, for HITMAN 3, of the Hitman: Absolution PRIM at @p path, once @p fit, when there is one, has
    changed its meshes."""
    meshes, rig = read_absolution_prim(path)
    if fit is not None:
        fit(meshes)
    weighted = any(mesh.sub_type == ABSOLUTION_WEIGHTED for mesh in meshes)
    if weighted and any(mesh.sub_type != ABSOLUTION_WEIGHTED for mesh in meshes):
        raise ValueError("only some of its meshes are weighted")
    prim = RenderPrimitive()
    prim.header = PrimObjectHeader()
    prim.header.property_flags = PrimObjectHeaderPropertyFlags(HM3_WEIGHTED_FLAGS if weighted else 0b10)
    if weighted:
        prim.header.bone_rig_resource_index = rig
    for source in meshes:
        mesh = PrimMeshWeighted() if weighted else PrimMesh()
        if weighted:
            mesh.prim_object.sub_type = PrimObjectSubtype.Weighted
        mesh.prim_object.lodmask = source.lod_mask
        mesh.prim_object.material_id = source.material_id
        mesh.prim_object.color1 = [0, 0, 0, 0]
        # The axes that a billboard doesn't turn around, which both games keep in the same bits.
        mesh.prim_object.properties = PrimObjectPropertyFlags(source.properties & 0b111)
        # 16 bits of a wide mesh, such as a level's ground, would show as gaps to the ones beside it.
        if np.ptp(source.positions, axis=0).max() > 60:
            mesh.prim_object.properties.setHighResolution()
        sub_mesh = mesh.sub_mesh
        sub_mesh.prim_object = copy.deepcopy(mesh.prim_object)
        sub_mesh.prim_object.prims = Prims(0)
        sub_mesh.prim_object.sub_type = PrimObjectSubtype.Standard
        sub_mesh.indices = source.triangles.ravel().tolist()
        for position, normal, tangent, bitangent, uvs in zip(
                source.positions.tolist(), source.normals.tolist(), source.tangents.tolist(),
                source.bitangents.tolist(), source.uvs.tolist()):
            vertex = Vertex()
            vertex.position = [*position, 1]
            vertex.normal = normal
            vertex.tangent = tangent
            vertex.bitangent = bitangent
            vertex.uv = uvs
            # White, as convert_prim says.
            vertex.color = [255, 255, 255, 255]
            sub_mesh.vertexBuffer.vertices.append(vertex)
        if weighted:
            for vertex, bones, weights in zip(sub_mesh.vertexBuffer.vertices, source.bones.tolist(),
                                              source.weights.tolist()):
                vertex.joint = [bones, [0] * 4]
                vertex.weight = [weights, [0] * 4]
            mesh.pack_weights()
            mesh.build_bone_tables()
        add_bullet_boxes(sub_mesh)
        prim.header.object_table.append(mesh)
    return prim


def without_shards(objects):
    """The @p objects of a linked PRIM without the pieces the game shows only once it breaks, when it has those: then
    its first bone has the whole object, and the others its shards, in the same place. Otherwise, as for a chandelier
    whose bulbs break, all of them."""
    points = {}
    for obj in objects:
        for vertex in obj.sub_mesh.vertexBuffer.vertices:
            points.setdefault(vertex.joint[0][0], []).append(vertex.position[:3])
    bounds = {bone: (np.min(positions, axis=0), np.max(positions, axis=0)) for bone, positions in points.items()}
    if len(bounds) < 2:
        return objects
    whole = min(bounds)
    low = np.min([bone_low for bone_low, _ in bounds.values()], axis=0)
    high = np.max([bone_high for _, bone_high in bounds.values()], axis=0)
    missing = max(np.max(bounds[whole][0] - low), np.max(high - bounds[whole][1]))
    if missing > 0.15 * np.max(high - low):
        return objects
    kept = []
    for obj in objects:
        vertices = obj.sub_mesh.vertexBuffer.vertices
        indices = [index for start in range(0, len(obj.sub_mesh.indices) - 2, 3)
                   for index in obj.sub_mesh.indices[start:start + 3]
                   if vertices[obj.sub_mesh.indices[start]].joint[0][0] == whole]
        if indices:
            used = sorted(set(indices))
            places = {index: place for place, index in enumerate(used)}
            kept.append((obj, [vertices[index] for index in used], [places[index] for index in indices]))
    lods = [0, 0]
    for obj in objects:
        lods[0] |= obj.prim_object.lodmask
    for obj, _, _ in kept:
        lods[1] |= obj.prim_object.lodmask
    if lods[0] != lods[1]:
        return objects
    for obj, vertices, indices in kept:
        obj.sub_mesh.vertexBuffer.vertices = vertices
        obj.sub_mesh.indices = indices
    return [obj for obj, _, _ in kept]


def convert_prim(source_game, target_game, source_path, output_path):
    """Writes the @p source_game PRIM at @p source_path as a @p target_game PRIM at @p output_path, with the same
    objects, LODs and material slots. Returns how many material slots its objects use, the PRIM's first references being
    its materials, one for each slot, and the slot that has its bone rig instead, or None when it isn't weighted."""
    if (source_game, target_game) not in PRIM_CONVERSIONS:
        raise ValueError("NavKit can't convert %s PRIMs to %s's" % (source_game, target_game))
    if source_game == "HMA":
        prim = absolution_prim(source_path)
        if not prim.header.object_table:
            raise ValueError("it has no meshes")
        with open(os.fsencode(output_path), "wb") as file:
            prim.write(BinaryReader(file))
        return prim_slots(prim)
    with open(os.fsencode(source_path), "rb") as file:
        prim = RenderPrimitive()
        prim.read(BinaryReader(file))
    if not prim.header.is_knt:
        raise ValueError("it is not a 007 First Light PRIM")
    objects = [obj for obj in prim.header.object_table if obj is not None]
    if not objects:
        raise ValueError("it has no meshes")
    # Flags as HITMAN 3's static PRIMs have them: the header has frames, and not First Light's bit 4, which HITMAN 3
    # doesn't define.
    header_flags = prim.header.property_flags
    # What breaks into pieces, such as a glass wall, is linked: each piece follows a bone. Its vertices are where the
    # whole mesh has them, so it converts to a static mesh, without the bones and the shards.
    linked = header_flags.isLinkedObject()
    weighted = header_flags.isWeightedObject()
    header_flags.bitfield = HM3_WEIGHTED_FLAGS if weighted else \
        (header_flags.bitfield & (0b1100000000 if linked else 0b1100000001)) | 0b10
    if linked:
        prim.header.bone_rig_resource_index = 0xFFFFFFFF
        objects = without_shards(objects)
        prim.header.object_table = objects
    for obj in objects:
        if obj.prim_object.sub_type == PrimObjectSubtype.Linked:
            obj.prim_object.sub_type = PrimObjectSubtype.Standard
            add_bullet_boxes(obj.sub_mesh)
        if weighted:
            obj.prim_object.sub_type = PrimObjectSubtype.Weighted
            obj.pack_weights()
            obj.build_bone_tables()
        # Every vertex gets white in a vertex colour stream, as a Blender mesh with a white colour attribute exports:
        # HITMAN 3 draws a mesh that has one colour for all its vertices (useColor1), as 007 First Light's have, black.
        # First Light's colours are for its own materials, which the mod doesn't use. The sub mesh's object header is a
        # shallow copy of the mesh's, so it gets one of its own.
        mesh_object = obj.prim_object
        for vertex in obj.sub_mesh.vertexBuffer.vertices:
            vertex.color = [255, 255, 255, 255]
        mesh_object.properties = PrimObjectPropertyFlags(mesh_object.properties.bitfield & ~0b100000)
        mesh_object.color1 = [0, 0, 0, 0]
        obj.sub_mesh.prim_object = copy.copy(mesh_object)
        obj.sub_mesh.prim_object.color1 = [0, 0, 0, 0]
        if weighted:
            obj.sub_mesh.prim_object.prims = Prims(0)
            obj.sub_mesh.prim_object.sub_type = PrimObjectSubtype.Standard
    # A HITMAN 3 PRIM's bounding box is the one of its objects, which writing it works out again.
    prim.header.min = [sys.float_info.max] * 3
    prim.header.max = [-sys.float_info.max] * 3
    with open(os.fsencode(output_path), "wb") as file:
        prim.write(BinaryReader(file))
    return prim_slots(prim)


def prim_slots(prim):
    """How many references the objects of a HITMAN 3 @p prim use, and which of those is its bone rig, or None."""
    slots = max(obj.prim_object.material_id for obj in prim.header.object_table) + 1
    if not prim.header.property_flags.isWeightedObject():
        return slots, None
    return max(slots, prim.header.bone_rig_resource_index + 1), prim.header.bone_rig_resource_index


class BoneRig:
    """A bone rig (BORG): the bones of a weighted PRIM and how they are when nothing moves them. The layout of 007 First
    Light's and HITMAN 3's is from io_scene_glacier's file_borg/format.py, and of Hitman: Absolution's, which is almost
    HITMAN 3's, from HitmanAbsolutionEditor's src/Resources/BoneRig.cpp. The poses of faces are not read, as 007 First
    Light has none and Absolution's have no scale, nor the bones of 007 First Light that twist with others."""
    LOOK_AT = 1
    LOOK_AT_SIZE = 56
    BONE_SIZE = 64  # center, previous bone, size, name and body part

    def __init__(self, data, game):
        header, = struct.unpack_from("<I", data, 0)
        count, _, bones, poses, matrices, constraints = struct.unpack_from("<6I", data, header)
        if not 0 < count <= 1024:
            raise ValueError("it is not a bone rig")
        self.count = count
        self.bones, self.poses, self.matrices = (self.block(data, offset, count * size) for offset, size in (
            (bones, self.BONE_SIZE), (poses, 32), (matrices, 48)))
        self.look_ats = b""
        constraint_count, = struct.unpack_from("<I", data, constraints)
        if game != "KNT" and constraint_count > 0 and data[constraints + 4] == self.LOOK_AT:
            self.look_ats = self.block(data, constraints + 4, constraint_count * self.LOOK_AT_SIZE)

    @staticmethod
    def block(data, offset, size):
        if offset + size > len(data):
            raise ValueError("its data ends early")
        return data[offset:offset + size]

    def names(self):
        """The bones' names, in lower case."""
        return [self.bones[start + 28:start + 62].split(b"\0")[0].decode("latin-1").lower()
                for start in range(0, len(self.bones), self.BONE_SIZE)]

    def parents(self):
        """The index of each bone's parent, which is none of the bones' for the first."""
        return [struct.unpack_from("<i", self.bones, start + 12)[0] for start in range(0, len(self.bones), self.BONE_SIZE)]

    def to_bones(self):
        """The matrices (bones, 4, 4) that take a row vector from the space of the rig to that of each bone."""
        matrices = np.zeros((self.count, 4, 4))
        matrices[:, :, :3] = np.frombuffer(self.matrices, "<f4").reshape(-1, 4, 3)
        matrices[:, 3, 3] = 1
        return matrices

    def write(self, br):
        """Writes it as HITMAN 3's."""
        def write_block(data):
            offset = br.tell()
            br.writeHex(data)
            br.align(16)
            return offset

        look_at_count = len(self.look_ats) // self.LOOK_AT_SIZE
        br.writeUInt64(0)  # the header's offset, once it is known
        br.writeUInt64(0)
        pose_header = write_block(bytes(40))
        offsets = [write_block(block) for block in (
            self.bones, self.poses, self.matrices, struct.pack("<I", look_at_count) + self.look_ats)]
        header = write_block(struct.pack("<8IQ", self.count, self.count - look_at_count, *offsets, pose_header, 0, 0))
        br.seek(0)
        br.writeUInt64(header)


def convert_rig(source_game, source_path, output_path):
    """Writes the @p source_game BORG at @p source_path as HITMAN 3's at @p output_path."""
    with open(os.fsencode(source_path), "rb") as file:
        rig = BoneRig(file.read(), source_game)
    if rig.count > HM3_MAX_BONES:
        raise ValueError("it has %d bones, and one of HITMAN 3 can have %d" % (rig.count, HM3_MAX_BONES))
    with open(os.fsencode(output_path), "wb") as file:
        rig.write(BinaryReader(file))


def is_body_bone(name):
    """Whether the bone @p name moves a part of a person, and not what they carry, whose place each game has its own."""
    return "attacher" not in name


def matching_bones(source, target):
    """For each bone of the rig @p source, the one of @p target that does its work: the one of the same name, or else
    its nearest parent's, as for most of a face."""
    targets = {}
    for index, name in enumerate(target.names()):
        targets.setdefault(name, index)
    names, parents = source.names(), source.parents()
    matches = []
    for bone in range(source.count):
        for _ in range(source.count):
            if (names[bone] in targets and is_body_bone(names[bone])) or not 0 <= parents[bone] < source.count:
                break
            bone = parents[bone]
        matches.append(targets.get(names[bone], 0))
    return np.array(matches)


# What a rig has when it is a person's.
PERSON_BONES = ("pelvis", "spine2", "neck", "head", "l_upperarm", "r_upperarm", "l_hand", "r_hand", "l_foot", "r_foot")


def rig_difference(source, target):
    """How far, on average, the bones of the rig @p source are from those of the same names of @p target, in metres.
    Raises ValueError when one is not a person's."""
    places = []
    for rig in (source, target):
        to_rig = np.linalg.pinv(rig.to_bones())
        names = rig.names()
        if any(name not in names for name in PERSON_BONES):
            raise ValueError("it is not a person's")
        places.append({name: to_rig[index][3, :3] for index, name in enumerate(names) if is_body_bone(name)})
    return float(np.mean([np.linalg.norm(place - places[1][name]) for name, place in places[0].items()
                          if name in places[1]]))


def fit_to_rig(meshes, source, target):
    """Puts the weighted AbsolutionMesh @p meshes of the rig @p source on @p target: each vertex goes where its bones
    are in @p target, and follows those."""
    matches = matching_bones(source, target)
    # The bone of the source that has the match's own place, as a bone of the face without one moves with the head.
    names, target_names = source.names(), target.names()
    own = np.array([names.index(target_names[match]) if target_names[match] in names else 0 for match in matches])
    moves = source.to_bones()[own] @ np.linalg.pinv(target.to_bones())[matches]
    for mesh in meshes:
        if mesh.sub_type != ABSOLUTION_WEIGHTED:
            raise ValueError("only some of its meshes are weighted")
        weights = mesh.weights / np.maximum(mesh.weights.sum(1, keepdims=True), 1e-6)
        moved = np.einsum("vb,vbij->vij", weights, moves[mesh.bones])
        mesh.positions = np.einsum("vi,vij->vj", mesh.positions, moved[:, :3, :3]) + moved[:, 3, :3]
        for name in ("normals", "tangents", "bitangents"):
            directions = getattr(mesh, name).copy()
            turned = np.einsum("vi,vij->vj", directions[:, :3], moved[:, :3, :3])
            directions[:, :3] = turned / np.maximum(np.linalg.norm(turned, axis=1, keepdims=True), 1e-6)
            setattr(mesh, name, directions)
        # Two bones can have the same match.
        mesh.bones = matches[mesh.bones]
        mesh.weights = weights.copy()
        for first in range(4):
            for second in range(first + 1, 4):
                same = mesh.bones[:, first] == mesh.bones[:, second]
                mesh.weights[same, first] += mesh.weights[same, second]
                mesh.weights[same, second] = 0


def convert_person(prim_path, rig_path, target_rig_paths, output_path):
    """Writes the Hitman: Absolution character PRIM at @p prim_path, whose rig is the BORG at @p rig_path, at
    @p output_path as a body part for the one of HITMAN 3's rigs @p target_rig_paths that is most like its own. Returns
    what convert_prim does, and the index of that rig."""
    def read_rig(path, game):
        with open(os.fsencode(path), "rb") as file:
            return BoneRig(file.read(), game)

    source = read_rig(rig_path, "HMA")
    targets = [read_rig(path, "HM3") for path in target_rig_paths]
    differences = [rig_difference(source, target) for target in targets]
    chosen = differences.index(min(differences))
    prim = absolution_prim(prim_path, lambda meshes: fit_to_rig(meshes, source, targets[chosen]))
    if not prim.header.object_table:
        raise ValueError("it has no meshes")
    with open(os.fsencode(output_path), "wb") as file:
        prim.write(BinaryReader(file))
    return *prim_slots(prim), chosen


def convert_prim_list(source_game, target_game, paths, output_dir):
    """Converts the @p source_game PRIMs at @p paths, and the BORGs, to @p target_game's of the same file names in
    @p output_dir, printing a line for each: "NAVKIT_PRIM_CONVERTED <file name> <material slots>", with the slot of the
    bone rig after it for a weighted PRIM, "NAVKIT_PRIM_RIG_CONVERTED <file name>", or "NAVKIT_PRIM_FAILED <file name>
    <reason>". A path that has others after it, each after a |, is of a character: its PRIM, its BORG and the BORGs of
    HITMAN 3 to choose from, for convert_person. Its line has the index of the chosen one last."""
    for path in paths:
        path, *rigs = path.split("|")
        name = os.path.basename(path)
        try:
            if rigs:
                slots, rig, chosen = convert_person(path, rigs[0], rigs[1:], os.path.join(output_dir, name))
                print("NAVKIT_PRIM_CONVERTED %s %d %d %d" % (name, slots, rig, chosen), flush=True)
                continue
            if name.upper().endswith(".BORG"):
                convert_rig(source_game, path, os.path.join(output_dir, name))
                print("NAVKIT_PRIM_RIG_CONVERTED %s" % name, flush=True)
                continue
            slots, rig = convert_prim(source_game, target_game, path, os.path.join(output_dir, name))
            print("NAVKIT_PRIM_CONVERTED %s %d%s" % (name, slots, "" if rig is None else " %d" % rig), flush=True)
        except Exception as error:
            print("NAVKIT_PRIM_FAILED %s %s" % (name, str(error).replace("\n", " ")), flush=True)


class CollisionWriter:
    """Writes HITMAN 3's collision meshes (ALOC) with alocgen, the Glacier Modding Team's library, in @p folder.
    Raises OSError when it can't be loaded, as on macOS, which it isn't built for."""
    TRIANGLE_MESH = 2
    STATIC = 1
    STATIC_LAYER = 1  # STATIC_COLLIDABLES_ONLY
    CONVEX_MESH = 1
    RIGID_BODY = 2
    DYNAMIC_LAYER = 2  # DYNAMIC_COLLIDABLES_ONLY

    class Settings(ctypes.Structure):
        _fields_ = [("data_type", ctypes.c_uint32), ("collider_type", ctypes.c_uint32)]

    def __init__(self, folder):
        if os.name == "nt":
            names = ["PxFoundation_x64.dll", "PhysX3Common_x64.dll", "PhysX3_x64.dll", "PhysX3Cooking_x64.dll",
                     "alocgen.dll"]
        else:
            names = ["libPxFoundation_x64.so", "libPhysX3Common_x64.so", "libPhysX3_x64.so", "libPhysX3Cooking_x64.so",
                     "libalocgen.so"]
        # The library's dependencies are found once they are loaded.
        self.libraries = [ctypes.CDLL(os.path.join(folder, name)) for name in names]
        self.library = self.libraries[-1]

    def write(self, vertices, triangles, path):
        points = np.ascontiguousarray(vertices, dtype=np.float32)
        indices = np.ascontiguousarray(triangles, dtype=np.uint32)
        library = self.library
        library.NewPhysics.restype = None
        library.NewPhysics()
        library.SetCollisionSettings(ctypes.byref(self.Settings(self.TRIANGLE_MESH, self.STATIC)))
        library.AddTriangleMesh.argtypes = (ctypes.c_uint32, ctypes.POINTER(ctypes.c_float), ctypes.c_uint32,
                                            ctypes.POINTER(ctypes.c_uint32), ctypes.c_uint64)
        library.AddTriangleMesh(points.size, points.ctypes.data_as(ctypes.POINTER(ctypes.c_float)), len(indices),
                                indices.ctypes.data_as(ctypes.POINTER(ctypes.c_uint32)), self.STATIC_LAYER)
        self.save(path)

    def write_moving_box(self, vertices, path):
        """Writes the box around @p vertices as the collision of something that moves, as HITMAN 3's doors have it."""
        low, high = np.min(vertices, axis=0), np.max(vertices, axis=0)
        corners = np.ascontiguousarray([[(low, high)[corner >> axis & 1][axis] for axis in range(3)]
                                        for corner in range(8)], dtype=np.float32)
        sides = np.ascontiguousarray([(0, 2, 1), (1, 2, 3), (4, 5, 6), (5, 7, 6), (0, 1, 4), (1, 5, 4), (2, 6, 3),
                                      (3, 6, 7), (0, 4, 2), (2, 4, 6), (1, 3, 5), (3, 7, 5)], dtype=np.uint32)
        library = self.library
        library.NewPhysics.restype = None
        library.NewPhysics()
        library.SetCollisionSettings(ctypes.byref(self.Settings(self.CONVEX_MESH, self.RIGID_BODY)))
        library.AddConvexMesh.argtypes = (ctypes.c_uint32, ctypes.POINTER(ctypes.c_float), ctypes.c_uint32,
                                          ctypes.POINTER(ctypes.c_uint32), ctypes.c_uint64)
        library.AddConvexMesh(corners.size, corners.ctypes.data_as(ctypes.POINTER(ctypes.c_float)), len(sides),
                              sides.ctypes.data_as(ctypes.POINTER(ctypes.c_uint32)), self.DYNAMIC_LAYER)
        self.save(path)

    def save(self, path):
        self.library.Write(os.fsencode(path))
        if not os.path.isfile(path) or os.path.getsize(path) == 0:
            raise OSError("alocgen did not write it")


def split_mesh(tile, triangles, limit=0xFFFF):
    """The triangles in parts of at most limit points each, for the 16-bit indices of a PRIM."""
    if len(np.unique(triangles)) <= limit:
        return [triangles]
    centres = tile.vertices[triangles].mean(axis=1)
    axis = int(np.argmax(np.ptp(centres[:, :2], axis=0)))
    order = np.argsort(centres[:, axis], kind="stable")
    half = len(order) // 2
    return split_mesh(tile, triangles[order[:half]], limit) + split_mesh(tile, triangles[order[half:]], limit)


def terrain_prim(tile):
    """The RenderPrimitive, for HITMAN 3, of a terrain's tile, with one material."""
    prim = RenderPrimitive()
    prim.header = PrimObjectHeader()
    prim.header.property_flags = PrimObjectHeaderPropertyFlags(0b10)
    for triangles in split_mesh(tile, tile.triangles):
        points, indices = np.unique(triangles, return_inverse=True)
        mesh = PrimMesh()
        mesh.prim_object.lodmask = 0xFF
        mesh.prim_object.color1 = [0, 0, 0, 0]
        # Positions in floats: a tile is so wide that 16 bits would show as gaps between the tiles.
        mesh.prim_object.properties.setHighResolution()
        sub_mesh = mesh.sub_mesh
        sub_mesh.prim_object = copy.deepcopy(mesh.prim_object)
        sub_mesh.prim_object.prims = Prims(0)
        sub_mesh.indices = indices.ravel().tolist()
        for position, uv, normal in zip(tile.vertices[points].tolist(), tile.uvs[points].tolist(),
                                        tile.normals[points]):
            vertex = Vertex()
            vertex.position = [*position, 1]
            # The texture's axes are x and y, so the tangents are the ground's slopes along them.
            tangent = np.array([normal[2], 0, -normal[0]]) / math.hypot(normal[2], normal[0])
            bitangent = np.cross(normal, tangent)
            vertex.normal = [*normal.tolist(), 0]
            vertex.tangent = [*tangent.tolist(), 0]
            vertex.bitangent = [*bitangent.tolist(), 0]
            vertex.uv = [uv]
            vertex.color = [255, 255, 255, 255]
            sub_mesh.vertexBuffer.vertices.append(vertex)
        add_bullet_boxes(sub_mesh)
        prim.header.object_table.append(mesh)
    return prim


def add_bullet_boxes(sub_mesh):
    """Gives a sub mesh the boxes around each 32 of its triangles that bullets are tested against, in 255ths of its
    bounds."""
    points = np.array([vertex.position[:3] for vertex in sub_mesh.vertexBuffer.vertices])
    low, size = points.min(axis=0), np.maximum(np.ptp(points, axis=0), 1e-6)
    per_box = sub_mesh.collision.tri_per_chunk * 3
    sub_mesh.collision.box_entries = []
    for start in range(0, len(sub_mesh.indices), per_box):
        box_points = (points[sub_mesh.indices[start:start + per_box]] - low) / size * 255
        entry = BoxColiEntry()
        entry.min = np.floor(box_points.min(axis=0)).astype(int).clip(0, 255).tolist()
        entry.max = np.ceil(box_points.max(axis=0)).astype(int).clip(0, 255).tolist()
        sub_mesh.collision.box_entries.append(entry)


CONVERTED_TERRAINS_FILE = "navkit_converted_terrains.txt"


def convert_terrains(scene_path, terrain_dir, output_dir, alocgen_dir):
    """Writes each tile of the terrains of the scene at scene_path as a HITMAN 3 PRIM and, for one with collision, an
    ALOC, named after its texture, to output_dir. Writes a line for each tile, once all are done, to
    navkit_converted_terrains.txt: the index of the terrain in the scene, the tile's row and column, the lowest and
    highest x, y and z, and whether it has an ALOC; or "FAILED <reason>"."""
    os.makedirs(output_dir, exist_ok=True)
    results_path = os.path.join(output_dir, CONVERTED_TERRAINS_FILE)
    with contextlib.suppress(OSError):
        os.remove(results_path)
    with open(scene_path, encoding="utf-8") as file:
        terrains = json.load(file).get("terrains", [])
    lines = []
    writer = None
    if any(terrain.get("hasCollision") for terrain in terrains):
        try:
            writer = CollisionWriter(alocgen_dir)
        except OSError as error:
            lines.append("FAILED The ground has no collision, as alocgen can't be used: " + str(error))
    for index, terrain in enumerate(terrains):
        if not terrain.get("terrainData") or not terrain.get("pointDistance"):
            continue
        try:
            for tile in terrain_tiles(terrain, terrain_dir, False):
                path = os.path.join(output_dir, terrain_tile_name(terrain, tile))
                with open(os.fsencode(path + ".PRIM"), "wb") as file:
                    terrain_prim(tile).write(BinaryReader(file))
                has_collision = writer is not None and bool(terrain.get("hasCollision"))
                if has_collision:
                    writer.write(tile.vertices, tile.triangles, path + ".ALOC")
                bounds = [*tile.vertices.min(axis=0), *tile.vertices.max(axis=0)]
                lines.append("TILE %d %d %d %s %d" % (index, tile.row, tile.column,
                                                      " ".join("%.4f" % value for value in bounds), has_collision))
                print("NAVKIT_PRIM_TERRAIN " + terrain_tile_name(terrain, tile), flush=True)
        except Exception as error:
            lines.append("FAILED Terrain %s: %s" % (terrain.get("name", ""), str(error).replace("\n", " ")))
    write_converted_prims(results_path, lines)
    return 0


CONVERTED_ALOCS_FILE = "navkit_converted_alocs.txt"


def static_collision(path):
    """The points and triangles of an ALOC that is static or, such as a glass wall's, breaks into pieces, which it
    doesn't in a mod; None for another, such as a door's or a prop's that can be pushed, or one without shapes."""
    collection = bpy.data.collections.new("NavKitCollision")
    try:
        aloc, objects = load_aloc(path, collection)
        if aloc == -1:
            raise OSError("it can't be read")
        if aloc.collision_type not in (PhysicsCollisionType.STATIC, PhysicsCollisionType.SHATTER_LINKED) or not objects:
            return None
        mesh = objects[0].data
        mesh.calc_loop_triangles()
        vertices = np.empty(len(mesh.vertices) * 3, dtype=np.float32)
        mesh.vertices.foreach_get("co", vertices)
        triangles = np.empty(len(mesh.loop_triangles) * 3, dtype=np.int32)
        mesh.loop_triangles.foreach_get("vertices", triangles)
        return (vertices.reshape(-1, 3), triangles.reshape(-1, 3)) if len(triangles) > 0 else None
    finally:
        for obj in list(collection.objects):
            bpy.data.meshes.remove(obj.data)
        bpy.data.collections.remove(collection)


def prim_collision(path):
    """The points and triangles of a Hitman: Absolution PRIM's most detailed LOD, which the collision of a HITMAN 3
    mod of it is made from; None for one that has none."""
    meshes, _ = read_absolution_prim(path)
    # A PRIM can have no mesh for the first LOD.
    detailed = next(([mesh for mesh in meshes if mesh.lod_mask & 1 << lod] for lod in range(8)
                     if any(mesh.lod_mask & 1 << lod for mesh in meshes)), [])
    if not detailed:
        return None
    starts = np.cumsum([0] + [len(mesh.positions) for mesh in detailed[:-1]])
    points, indices = np.unique(np.concatenate([mesh.positions for mesh in detailed]).astype(np.float32), axis=0,
                                return_inverse=True)
    triangles = indices.ravel()[np.concatenate([mesh.triangles + start for mesh, start in zip(detailed, starts)])]
    sides = points[triangles]
    areas = np.linalg.norm(np.cross(sides[:, 1] - sides[:, 0], sides[:, 2] - sides[:, 0]), axis=1)
    triangles = triangles[areas > 1e-8]
    return (points, triangles) if len(triangles) > 0 else None


def convert_alocs(list_path, output_dir, alocgen_dir):
    """Writes the shape of each static 007 First Light ALOC, or Hitman: Absolution PRIM, in the file at list_path, one
    path a line, as a HITMAN 3 ALOC of the same name to output_dir. A PRIM after "moving " is of something that moves,
    such as a door, whose ALOC is a box named "<name>_moving". Writes a line for each, once all are done, to
    navkit_converted_alocs.txt: "CONVERTED <file name>", "NOT_STATIC <file name>" or "FAILED <reason>"."""
    with open(list_path, encoding="utf-8") as file:
        paths = [line.strip() for line in file if line.strip()]
    os.makedirs(output_dir, exist_ok=True)
    results_path = os.path.join(output_dir, CONVERTED_ALOCS_FILE)
    with contextlib.suppress(OSError):
        os.remove(results_path)
    lines = []
    try:
        writer = CollisionWriter(alocgen_dir)
    except OSError as error:
        writer = None
        lines.append("FAILED The meshes have no collision, as alocgen can't be used: " + str(error))
    for path in paths if writer is not None else []:
        is_moving = path.startswith("moving ")
        path = path.removeprefix("moving ")
        base, extension = os.path.splitext(os.path.basename(path))
        name = base + ("_moving" if is_moving else "") + ".ALOC"
        try:
            shape = prim_collision(path) if extension.upper() == ".PRIM" else static_collision(path)
            if shape is None:
                lines.append("NOT_STATIC " + name)
                continue
            if is_moving:
                writer.write_moving_box(shape[0], os.path.join(output_dir, name))
            else:
                writer.write(*shape, os.path.join(output_dir, name))
            lines.append("CONVERTED " + name)
        except Exception as error:
            lines.append("FAILED %s: %s" % (name, str(error).replace("\n", " ")))
    write_converted_prims(results_path, lines)
    return 0


def bundled_python():
    """The Python that Blender runs on, which can run this script without Blender's modules; None outside Blender."""
    for name in ("python.exe", "python3", "python"):
        path = os.path.join(sys.prefix, "bin", name)
        if os.path.isfile(path):
            return path
    return None


CONVERTED_PRIMS_FILE = "navkit_converted_prims.txt"


def convert_prims(source_game, target_game, list_path, output_dir, workers):
    """Converts each @p source_game PRIM in the file @p list_path, one path a line, to a @p target_game PRIM of the same
    file name in @p output_dir, in up to @p workers processes of Blender's Python. Prints the lines convert_prim_list prints,
    and writes them, once every PRIM is done, to navkit_converted_prims.txt in @p output_dir."""
    with open(list_path, encoding="utf-8") as file:
        paths = [line.strip() for line in file if line.strip()]
    os.makedirs(output_dir, exist_ok=True)
    results_path = os.path.join(output_dir, CONVERTED_PRIMS_FILE)
    with contextlib.suppress(OSError):
        os.remove(results_path)
    results = []
    python = bundled_python()
    workers = max(1, min(workers, len(paths) // 16 + 1))
    if python is None or workers == 1:
        with contextlib.redirect_stdout(Tee(sys.stdout, results)):
            convert_prim_list(source_game, target_game, paths, output_dir)
        write_converted_prims(results_path, results)
        return 0
    # Each worker gets every workers-th PRIM, so large and small ones are shared out.
    processes = []
    for worker in range(workers):
        worker_list = os.path.join(output_dir, "navkit_prims_%d.txt" % worker)
        with open(worker_list, "w", encoding="utf-8") as file:
            file.write("\n".join(paths[worker::workers]))
        processes.append((worker_list, subprocess.Popen(
            [python, "-I", os.path.abspath(__file__), "--", "--convert-prims-worker", source_game, target_game,
             worker_list, output_dir],
            stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True, encoding="utf-8", errors="replace")))
    print_lock = threading.Lock()

    def relay(process):
        for line in process.stdout:
            line = line.rstrip("\n")
            with print_lock:
                print(line, flush=True)
                if line.startswith("NAVKIT_PRIM_"):
                    results.append(line)

    threads = [threading.Thread(target=relay, args=(process,)) for _, process in processes]
    for thread in threads:
        thread.start()
    for thread in threads:
        thread.join()
    for worker_list, process in processes:
        process.wait()
        with contextlib.suppress(OSError):
            os.remove(worker_list)
    write_converted_prims(results_path, results)
    return 0


class Tee:
    """A stream that writes to @p stream and keeps the NAVKIT_PRIM_ lines in @p lines."""

    def __init__(self, stream, lines):
        self.stream = stream
        self.lines = lines

    def write(self, text):
        self.lines.extend(line for line in text.splitlines() if line.startswith("NAVKIT_PRIM_"))
        return self.stream.write(text)

    def flush(self):
        self.stream.flush()


def write_converted_prims(path, lines):
    """Writes the result @p lines to @p path through a temporary file, so the file is there only when complete."""
    with open(path + ".tmp", "w", encoding="utf-8") as file:
        file.write("\n".join(lines) + "\n")
    os.replace(path + ".tmp", path)


def main():
    argv = sys.argv
    if "--convert-prims" in argv:
        # blender -b -P Glacier2Glb.py -- --convert-prims <source game> <target game> <file listing the PRIMs>
        #     <output folder> [workers]
        arguments = argv[argv.index("--convert-prims") + 1:]
        return convert_prims(arguments[0].upper(), arguments[1].upper(), arguments[2], arguments[3],
                             int(arguments[4]) if len(arguments) > 4 else os.cpu_count())
    if "--convert-prims-worker" in argv:
        arguments = argv[argv.index("--convert-prims-worker") + 1:]
        with open(arguments[2], encoding="utf-8") as file:
            convert_prim_list(arguments[0], arguments[1], [line.strip() for line in file if line.strip()],
                              arguments[3])
        return 0
    if "--convert-terrains" in argv:
        # blender -b -P Glacier2Glb.py -- --convert-terrains <nav.json> <folder of the TDATs and TDPKs> <output folder>
        #     <alocgen's folder>
        return convert_terrains(*argv[argv.index("--convert-terrains") + 1:][:4])
    if "--convert-alocs" in argv:
        # blender -b -P Glacier2Glb.py -- --convert-alocs <file listing the ALOCs> <output folder> <alocgen's folder>
        return convert_alocs(*argv[argv.index("--convert-alocs") + 1:][:3])
    log("TRACE",
        "Usage: blender -b -P Glacier2Glb.py -- <nav.json path> <output.glb path> <mesh type (ALOC | PRIM)> <LOD Mask e.g. 11111111> <Build Type (copy | instance)> <Culling enabled (true | false)> <apply textures (true | false)> <debug logs enabled (true | false)>",
        "main")
    argv = sys.argv
    argv = argv[argv.index("--") + 1:]
    log("INFO", "blender.exe called with args: " + str(argv), "main")  # --> ['example', 'args', '123']
    scene_path = argv[0]
    output_path = argv[1]
    mesh_type = argv[2]
    lod_mask = argv[3]
    build_type = argv[4]
    filter_to_include_box = argv[5] == "true"
    apply_textures = argv[6] == "true"
    if len(argv) > 7 and argv[7] == "true":
        log("INFO", "Enabling debug logs", "main"),
        glacier2glb_enabled_log_levels.append("DEBUG")
        glacier2glb_enabled_log_levels.append("TRACE")

    bpy.ops.object.select_all(action='SELECT')
    bpy.ops.object.delete()

    # Ensure the render engine is set to EEVEE so transparency properties are active. Blender 4.2 to 4.5 call it
    # 'BLENDER_EEVEE_NEXT'; earlier and later versions call it 'BLENDER_EEVEE'. It only matters when the .blend file
    # is viewed, so a Blender that names it otherwise keeps its default engine rather than failing the build.
    engines = bpy.types.RenderSettings.bl_rna.properties["engine"].enum_items.keys()
    eevee = next((engine for engine in ('BLENDER_EEVEE_NEXT', 'BLENDER_EEVEE') if engine in engines), None)
    if eevee is not None:
        bpy.context.scene.render.engine = eevee
    output_to_blend = output_path.endswith('.both') or output_path.endswith('.blend')
    scenario = glacier2glb(scene_path, output_path, mesh_type, lod_mask, build_type, filter_to_include_box,
                             apply_textures, output_to_blend)
    if scenario == 1:
        log("INFO", 'Failed to import scenario "%s"' % scene_path, "main")
        return 1

    log("INFO", "Script finished, waiting...", "main")
    try:
        sys.stdout.flush()
        os.fsync(sys.stdout.fileno())
    except OSError:
        pass
    return None


# Custom properties of an instance build's placement objects: the hash of the mesh they place, and the IDs of the
# entities at their points, comma-separated and in point order.
PLACEMENT_MESH_HASH = "navkit_mesh_hash"
PLACEMENT_ENTITY_IDS = "navkit_entity_ids"


def split_placement_into_entity_objects(obj, source_object, collections):
    """Adds an object per point of an instance build's placement object to its @p collections, named
    <mesh hash>_<entity ID> like a copy build's objects, so that NavKit can tell which entity a point of the GLB belongs
    to. The objects share the source object's mesh, so the GLB stores it once. The caller takes the placement object
    out of the scene. Returns False, changing nothing, when the placement object has no entity IDs (it is from an older
    .blend) or they don't match its points."""
    entity_ids = obj.get(PLACEMENT_ENTITY_IDS)
    mesh_hash = obj.get(PLACEMENT_MESH_HASH)
    if entity_ids is None or mesh_hash is None or source_object is None:
        return False
    entity_ids = entity_ids.split(",") if entity_ids else []
    points = obj.data
    if len(entity_ids) != len(points.vertices):
        return False
    rotations = points.attributes.get("rotation")
    scales = points.attributes.get("scale")
    if rotations is None or scales is None:
        return False
    for index, entity_id in enumerate(entity_ids):
        entity_obj = bpy.data.objects.new(mesh_hash + "_" + entity_id, source_object.data)
        # As HitmanMapNode's Instance on Points places it: the source's own geometry, rotated by the point's XYZ
        # Euler angles, scaled by its scale, and moved to the point.
        entity_obj.matrix_world = obj.matrix_world @ mathutils.Matrix.LocRotScale(
            points.vertices[index].co, mathutils.Euler(rotations.data[index].vector),
            mathutils.Vector(scales.data[index].vector))
        for collection in collections:
            collection.objects.link(entity_obj)
    return True


def collections_by_object(scene):
    """The collections each object of @p scene is in. Object.users_collection searches every collection on each call,
    which took seconds over an instance build's thousands of placement objects."""
    collections = {}
    for collection in [scene.collection] + list(scene.collection.children_recursive):
        for obj in collection.objects:
            collections.setdefault(obj, []).append(collection)
    return collections


def bake_geometry_node_instances():
    node_group_copies = {}
    geometry_node_objects = []
    source_objects = set()
    split_objects = []
    collections = collections_by_object(bpy.context.scene)
    for obj in list(bpy.context.scene.objects):
        node_modifiers = [modifier for modifier in obj.modifiers
                          if modifier.type == 'NODES' and modifier.node_group is not None]
        if len(node_modifiers) == 1 and len(obj.modifiers) == 1:
            source_object = node_modifiers[0].get('Socket_2')
            if split_placement_into_entity_objects(obj, source_object, collections.get(obj, [])):
                split_objects.append(obj)
                source_objects.add(source_object)
                continue
        for modifier in obj.modifiers:
            if modifier.type != 'NODES' or modifier.node_group is None:
                continue
            geometry_node_objects.append(obj)
            source_object = modifier.get('Socket_2')
            if source_object is not None:
                source_objects.add(source_object)
            original_group = modifier.node_group
            node_group = node_group_copies.get(original_group)
            if node_group is None:
                node_group = original_group.copy()
                node_group_copies[original_group] = node_group
                for output_node in (node for node in node_group.nodes if node.bl_idname == 'NodeGroupOutput'):
                    geometry_input = output_node.inputs.get('Geometry')
                    if geometry_input is None:
                        continue
                    for link in list(geometry_input.links):
                        if link.from_node.bl_idname == 'GeometryNodeRealizeInstances':
                            continue
                        from_socket = link.from_socket
                        to_socket = link.to_socket
                        node_group.links.remove(link)
                        realize = node_group.nodes.new('GeometryNodeRealizeInstances')
                        node_group.links.new(from_socket, realize.inputs['Geometry'])
                        node_group.links.new(realize.outputs['Geometry'], to_socket)
            modifier.node_group = node_group

    if geometry_node_objects:
        bpy.context.view_layer.update()
        depsgraph = bpy.context.evaluated_depsgraph_get()
        for obj in geometry_node_objects:
            evaluated_obj = obj.evaluated_get(depsgraph)
            baked_mesh = bpy.data.meshes.new_from_object(evaluated_obj, depsgraph=depsgraph)
            obj.data = baked_mesh
            for modifier in list(obj.modifiers):
                obj.modifiers.remove(modifier)

    # The placement objects and the hidden source objects leave the scene, so the export skips them; the entity objects
    # keep the source objects' meshes. They are unlinked rather than removed: removing an ID searches every other ID
    # for its users, which took longer than the rest of the export over thousands of objects. The .blend file, when
    # there is one, is saved before this.
    for obj in split_objects + list(source_objects):
        for collection in collections.get(obj, []):
            collection.objects.unlink(obj)


def save_glb_file(output_path: str):
    log("INFO", "Saving GLB file to: " + output_path, "main")
    bake_geometry_node_instances()
    # Blender's GLB export always embeds every texture, so each scene mesh would carry its own copy of shared
    # textures. Export a separate glTF instead, which writes each texture once beside it, then pack its JSON and
    # binary buffer into the GLB, keeping the textures as references to those files. The textures go in a
    # subfolder so they don't clutter the output folder.
    temp_gltf_path = os.path.splitext(output_path)[0] + ".tmp.gltf"
    with open(os.devnull, "w") as devnull, \
            contextlib.redirect_stdout(devnull), \
            contextlib.redirect_stderr(devnull):
        bpy.ops.export_scene.gltf(filepath=temp_gltf_path, export_format='GLTF_SEPARATE',
                                  export_texture_dir="textures", export_apply=True)
    pack_gltf_into_glb(temp_gltf_path, output_path)


def pack_gltf_into_glb(gltf_path: str, glb_path: str):
    gltf_dir = os.path.dirname(os.path.abspath(gltf_path))
    with open(gltf_path, "r", encoding="utf-8") as gltf_file:
        gltf = json.load(gltf_file)

    buffers = gltf.get("buffers", [])
    if len(buffers) > 1:
        raise RuntimeError("Expected at most one buffer in exported glTF, found " + str(len(buffers)))
    bin_data = b""
    bin_path = None
    if buffers:
        bin_path = os.path.join(gltf_dir, buffers[0].pop("uri"))
        with open(bin_path, "rb") as bin_file:
            bin_data = bin_file.read()
        buffers[0]["byteLength"] = len(bin_data)

    # Point each texture at its absolute path, so the GLB still finds its textures after it is copied elsewhere.
    # The path is written as a plain path, not percent-encoded, because Assimp uses an image uri as a file path
    # without decoding it.
    for image in gltf.get("images", []):
        if "uri" in image and not image["uri"].startswith("data:"):
            texture_path = os.path.abspath(os.path.join(gltf_dir, urllib.parse.unquote(image["uri"])))
            image["uri"] = texture_path.replace("\\", "/")

    json_data = json.dumps(gltf, separators=(",", ":")).encode("utf-8")
    json_data += b" " * (-len(json_data) % 4)
    bin_data += b"\x00" * (-len(bin_data) % 4)

    total_length = 12 + 8 + len(json_data) + (8 + len(bin_data) if bin_data else 0)
    with open(glb_path, "wb") as glb_file:
        glb_file.write(struct.pack("<4sII", b"glTF", 2, total_length))
        glb_file.write(struct.pack("<I4s", len(json_data), b"JSON"))
        glb_file.write(json_data)
        if bin_data:
            glb_file.write(struct.pack("<I4s", len(bin_data), b"BIN\x00"))
            glb_file.write(bin_data)

    os.remove(gltf_path)
    if bin_path:
        os.remove(bin_path)


def save_blend_file(output_path: str):
    log("INFO", "Saving blender file to: " + output_path, "main")
    bpy.ops.wm.save_as_mainfile(filepath=output_path, relative_remap=False)


if __name__ == "__main__":
    main()

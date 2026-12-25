"""
Converts the animations of Hitman: Absolution's people to HITMAN 3's (MJBA). People of both games have the same
skeleton, so a clip's bones keep their values. NavKit runs it in Blender, for its Python with numpy:

    blender -b --factory-startup -P AbsolutionAnimations.py -- <rig> <list file> <output folder>

<rig> is the skeleton (MRTR) of Hitman: Absolution's people. Each line of the list file is an act to make, with | between
its fields: its name, the path of its network (MRTN), or nothing for an act that repeats one clip, and the paths of the
clips (MJBA) that the network references, in order. An act becomes the three clips that an act of HITMAN 3 has:
<name>_enter.MJBA, <name>_loop.MJBA and <name>_exit.MJBA. What the network plays at random in between is in the loop.
Prints NAVKIT_ACT_CONVERTED <name>, or NAVKIT_ACT_FAILED <name> <reason>, for each, and writes the same to
navkit_converted_acts.txt in the output folder.

The reader is io_scene_glacier's file_mjba/absolution.py, and the writer its file_mjba/format.py.
"""

import os
import struct
import sys

import numpy as np

PAD = b"\xcd"
FPS = 30
POSITION_STEPS = 1 << 20
# The animation source header (ZAnimSourceIOI) of a clip without facial animation.
SOURCE_HEADER = bytes.fromhex("00" * 24 + "cd" * 24 + "0100" + "cd" * 6 + "48" + "00" * 23)

# Morpheme's nodes in the networks of acts.
NODE_CLIP = 0x10000
NODE_TRANSITION = 0x192


class AbsolutionError(Exception):
    pass


def qmul(a, b):
    """Hamilton product of xyzw quaternions, broadcasting"""
    ax, ay, az, aw = np.moveaxis(a, -1, 0)
    bx, by, bz, bw = np.moveaxis(b, -1, 0)
    return np.stack(
        [
            aw * bx + ax * bw + ay * bz - az * by,
            aw * by + ay * bw + az * bx - ax * bz,
            aw * bz + az * bw + ax * by - ay * bx,
            aw * bw - ax * bx - ay * by - az * bz,
        ],
        -1,
    )


def qconj(q):
    return q * np.array([-1, -1, -1, 1.0])


def qexp(v):
    """Quaternion exponential of a half-angle rotation vector"""
    angle = np.linalg.norm(v, axis=-1, keepdims=True)
    safe = np.where(angle < 1e-12, 1.0, angle)
    xyz = np.where(angle < 1e-12, v, v * np.sin(angle) / safe)
    return np.concatenate([xyz, np.cos(angle)], -1)


def qlog(q):
    s = np.linalg.norm(q[..., :3], axis=-1, keepdims=True)
    safe = np.where(s < 1e-12, 1.0, s)
    return np.where(s < 1e-12, 0.0, q[..., :3] * np.arctan2(s, q[..., 3:]) / safe)


def from_tqa(v, w_negative=None):
    """Tan quarter angle rotation vector to a quaternion"""
    mag2 = (v * v).sum(-1, keepdims=True)
    q = np.concatenate([2 * v, 1 - mag2], -1) / (1 + mag2)
    if w_negative is not None:
        q = np.where(np.asarray(w_negative)[..., None], -q, q)
    return q


def _steps(precision):
    precision = np.asarray(precision, np.int64)
    return np.where(precision == 0, 2.0**31, (1 << precision) - 1.0)


class _View:
    def __init__(self, data):
        self.data = data

    def get(self, fmt, offset):
        if offset < 0 or offset + struct.calcsize("<" + fmt) > len(self.data):
            raise AbsolutionError("The MJBA file is truncated or has an unknown layout")
        return struct.unpack_from("<" + fmt, self.data, offset)

    def array(self, dtype, count, offset):
        dtype = np.dtype(dtype)
        if offset < 0 or offset + dtype.itemsize * count > len(self.data):
            raise AbsolutionError("The MJBA file is truncated or has an unknown layout")
        return np.frombuffer(self.data, dtype, count, offset)

    def bits(self, offset, bit_offsets, widths, rows, stride):
        """Read little endian bit fields, one row of fields every stride bytes"""
        raw = np.frombuffer(self.data, np.uint8)
        byte = offset + np.asarray(rows)[:, None] * stride + (bit_offsets >> 3)[None]
        if byte.size and (byte.min() < 0 or byte.max() + 3 > len(raw)):
            raise AbsolutionError("The MJBA file is truncated or has an unknown layout")
        word = (
            raw[byte].astype(np.uint32)
            | raw[byte + 1].astype(np.uint32) << 8
            | raw[byte + 2].astype(np.uint32) << 16
        )
        mask = (np.uint32(1) << widths.astype(np.uint32)) - np.uint32(1)
        return ((word >> (bit_offsets & 7).astype(np.uint32)) & mask).astype(float)


def _align(value, size, base=0):
    return base + (value - base + size - 1) // size * size


class AbsolutionMjba:
    """
    The rotations and positions of every frame and animated bone, local to the parent bone, in centimeters.
    """

    def __init__(self):
        self.origin = (1.0, 0, 0, 0, 1.0, 0, 0, 0, 1.0, 0, 0, 0)
        self.fov_fps = 0
        self.curve = np.zeros(0, "<f4")  # field of view in degrees, per frame
        self.scales = np.zeros((0, 0, 3), "<f4")
        self.scales_fps = 0
        self.rig_bone_count = 0
        self.bones = []  # rig index of every animated bone
        self.fps = 30.0
        self.rotations = None  # [frame, bone, xyzw]
        self.positions = None  # [frame, bone, xyz]
        self.trajectory = None  # [frame, rotation xyzw + position xyz + 0]
        self.uses_bind = None
        self.bind = None
        self.source_type = "MBA"
        self.bind_pose = None  # raw float16 [bone, 7] or None
        self.bind_pose_used = None  # one bool per animated bone or None
        self.face_poses = b""
        self.has_trajectory = True
        self._data = b""

    @property
    def frame_count(self):
        return len(self.rotations)

    def _read(self, data, rig_rotations, rig_parents):
        view = _View(data)
        self.origin = view.get("12f", 0)

        _, fov_frames, self.fov_fps = view.get("Iii", 0x30)
        self.curve = view.array("<f4", fov_frames, 0x3C).copy()
        pos = 0x30 + _align(4 * fov_frames, 4) + 12

        _, frames, channels, self.scales_fps = view.get("Iiii", pos)
        self.scales = view.array("<f4", frames * channels * 3, pos + 16)
        self.scales = self.scales.reshape(frames, channels, 3).copy()
        pos += _align(12 * frames * channels, 4) + 16

        bone_map = pos
        self.rig_bone_count, bone_count, rig_offset, anim_offset = view.get("4I", pos)
        rig_to_anim = view.array("<u2", self.rig_bone_count, pos + rig_offset)
        self.bones = view.array("<u2", bone_count, pos + anim_offset).tolist()
        size = (
            _align(2 * self.rig_bone_count, 4) + _align(2 * bone_count, 4) + 143
        ) // 128 * 128
        ioi = bone_map + size
        for i, bone in enumerate(self.bones):
            if bone >= self.rig_bone_count or rig_to_anim[bone] != i:
                raise AbsolutionError("Unknown MJBA layout (bone map)")

        kind, = view.get("H", ioi + 0x14)
        base, = view.get("I", ioi + 0x1C)
        if kind not in (0, 1):
            raise AbsolutionError("Unknown animation type %d" % kind)
        self.source_type = ("QSA", "MBA")[kind]
        anim = ioi + base
        if self.source_type == "MBA":
            self._read_mba(view, anim, ioi, bone_count)
        else:
            self._read_qsa(view, anim, bone_count, rig_to_anim, rig_rotations, rig_parents)
        return self

    def _read_mba(self, view, anim, ioi, bone_count):
        duration, self.fps, _, sections, _, _, channel_sets, trajectory, _ = view.get(
            "ffIIIIIII", anim + 20
        )
        if channel_sets != bone_count:
            raise AbsolutionError("Unknown MJBA layout (channel count)")
        info = _align(anim + 56, 16, ioi)
        pointers = _align(info + 8 * sections, 16, ioi)
        section = _align(pointers + 4 * sections, 128, ioi)
        rotations, positions = [], []
        for i in range(sections):
            count, _ = view.get("II", section)
            if count != bone_count:
                raise AbsolutionError("Unknown MJBA layout (section)")
            channel = _align(section + 8, 16, ioi)
            pos = channel + 16 * count
            rot, loc = [], []
            for j in range(count):
                keys, _, pos_keys, _ = view.get("4I", channel + 16 * j)
                pos = _align(pos, 16, ioi)
                rot.append(view.array("<f4", keys * 4, pos).reshape(keys, 4))
                pos = _align(pos + 16 * keys, 16, ioi)
                loc.append(view.array("<f4", pos_keys * 4, pos).reshape(pos_keys, 4))
                pos = _align(pos + 16 * pos_keys, 16, ioi)
            # Every section after the first one repeats the last frame of the one before
            skip = 1 if i else 0
            rotations.append(np.stack(rot, 1)[skip:])
            positions.append(np.stack(loc, 1)[skip:, :, :3])
            section = _align(pos, 128, ioi)
        self.rotations = np.concatenate(rotations).astype(float)
        self.positions = np.concatenate(positions).astype(float)

        frames = len(self.rotations)
        self.trajectory = np.zeros((frames, 8))
        self.trajectory[:, 3] = 1
        self.has_trajectory = bool(trajectory)
        if trajectory:
            traj = _align(section, 16, ioi)
            freq, = view.get("f", traj + 8)
            keys, _, pos_keys, _ = view.get("4I", traj + 12)
            pos = _align(traj + 32, 16, ioi)
            rot = view.array("<f4", keys * 4, pos).reshape(keys, 4)
            pos = _align(pos + 16 * keys, 16, ioi)
            loc = view.array("<f4", pos_keys * 4, pos).reshape(pos_keys, 4)
            if keys == frames and pos_keys == frames:
                self.trajectory[:, :4] = rot
                self.trajectory[:, 4:7] = loc[:, :3]

    def _read_qsa(self, view, anim, bone_count, rig_to_anim, rig_rotations, rig_parents):
        (duration, self.fps, channel_sets, _, sections, info_offset, sets_offset,
         refs_offset, trajectory, _) = view.get("ffIIIIIIII", anim + 20)
        if channel_sets != bone_count:
            raise AbsolutionError("Unknown MJBA layout (channel count)")
        rig_count = self.rig_bone_count
        if len(rig_rotations) != rig_count:
            raise AbsolutionError(
                "The rig has %d bones, the animation is for %d"
                % (len(rig_rotations), rig_count)
            )

        sets = anim + sets_offset
        root_quat = np.array(view.get("4f", sets), float)
        counts = view.get("8B", sets + 16)
        root_id = counts[0]
        unch_pos, unch_quat, samp_pos, samp_quat, spl_pos, spl_quat = counts[2:]
        unch_pos_q = np.array(view.get("6f", sets + 48)).reshape(2, 3)
        unch_quat_q = np.array(view.get("6f", sets + 72)).reshape(2, 3)
        maps = _align(sets + 112, 4)
        names = ("unch_pos", "unch_quat", "samp_pos", "samp_quat", "spl_pos", "spl_quat")
        sizes = counts[2:]
        to_rig = {}
        for name, size in zip(names, sizes):
            to_rig[name] = view.array(np.uint8, size, maps).astype(int)
            maps += size
        unchanging = _align(maps, 4)
        unch_pos_data = view.array("<u2", unch_pos * 3, unchanging).reshape(-1, 3)
        if unch_pos:
            unchanging = _align(unchanging + 6 * unch_pos, 4)
        unch_quat_data = view.array("<u2", unch_quat * 3, unchanging).reshape(-1, 3)

        for name in names:
            if (to_rig[name] >= rig_count).any() or (rig_to_anim[to_rig[name]] == 0xFFFF).any():
                raise AbsolutionError("Unknown MJBA layout (channel map)")

        total = []
        for i in range(sections):
            start, _ = view.get("II", anim + info_offset + 8 * i)
            ref, = view.get("I", anim + refs_offset + 4 * i)
            total.append(
                self._read_qsa_section(view, anim + ref, counts, to_rig, rig_count)
            )

        frames = sum(len(p[1]) for p, _ in total) - (sections - 1)
        pos_out = np.zeros((frames, rig_count, 3))
        quat_out = np.zeros((frames, rig_count, 4))
        world = np.zeros((frames, rig_count), bool)
        quat_out[:] = np.asarray(rig_rotations, float)

        # Unchanging channels
        if unch_pos:
            lo, hi = unch_pos_q
            pos_out[:, to_rig["unch_pos"]] = unch_pos_data * (hi - lo) / 65535 + lo
        if unch_quat:
            lo, hi = unch_quat_q
            quat_out[:, to_rig["unch_quat"]] = from_tqa(unch_quat_data * (hi - lo) / 65535 + lo)

        frame = 0
        for i, ((pos_rows, pos_values), (quat_rows, quat_values)) in enumerate(total):
            # Every section after the first one repeats the last frame of the one before
            skip = 1 if i else 0
            n = len(pos_values) - skip
            pos_out[frame : frame + n][:, pos_rows] = pos_values[skip:]
            quat_out[frame : frame + n][:, quat_rows] = quat_values[skip:]
            world[frame : frame + n][:, quat_rows] = True
            frame += n

        # Sampled and spline rotations are in the space of the animation's root bone
        parents = np.asarray(rig_parents)
        root_saved = quat_out[:, root_id].copy()
        quat_out[:, root_id] = root_quat
        world[:, root_id] = True
        world[:, 0] = True
        for bone in range(rig_count - 1, root_id, -1):
            if rig_to_anim[bone] == 0xFFFF or not world[0, bone]:
                continue
            parent = parents[bone]
            parent_world = quat_out[:, parent]
            while not world[0, parent]:
                parent = parents[parent]
                parent_world = qmul(quat_out[:, parent], parent_world)
            quat_out[:, bone] = qmul(qconj(parent_world), quat_out[:, bone])
        quat_out[:, root_id] = root_saved

        self.rotations = quat_out[:, self.bones]
        self.positions = pos_out[:, self.bones]
        self.trajectory = np.zeros((frames, 8))
        self.trajectory[:, 3] = 1
        self.has_trajectory = bool(trajectory)
        if trajectory:
            self._read_qsa_trajectory(view, anim + trajectory, frames)

    def _read_qsa_section(self, view, section, counts, to_rig, rig_count):
        (_, start, frames, samp_pos, samp_quat, knots, spl_pos, spl_quat,
         samp_pos_stride, samp_quat_stride, spl_pos_stride, wneg_stride,
         spl_quat_keys_stride, spl_quat_tan_stride, samp_pos_sets, samp_quat_sets,
         spl_pos_sets, spl_quat_key_sets, spl_quat_tan_sets) = view.get("19H", section)
        pos_means = np.array(view.get("6f", section + 40)).reshape(2, 3)
        tan_means = np.array(view.get("6f", section + 64)).reshape(2, 3)
        pos = _align(section + 176, 4)

        def quantisation(sets, channels):
            nonlocal pos
            info = np.array(view.array("<f4", sets * 6, pos)).reshape(sets, 2, 3)
            pos = _align(pos + 24 * sets, 4)
            data = view.array(np.uint8, channels * 6, pos).reshape(channels, 6)
            pos = _align(pos + 6 * channels, 4)
            sums = view.array("<u2", channels * 3, pos).astype(np.int64)
            pos = _align(pos + 6 * channels, 4)
            ends = sums
            starts = np.concatenate([[0], sums[:-1]])
            widths = ends - starts
            axis = np.tile(np.arange(3), channels)
            qset = data[:, 3:].reshape(-1)
            lo = info[qset, 0, axis]
            hi = info[qset, 1, axis]
            scale = (hi - lo) / _steps(widths)
            means = data[:, :3].astype(float)
            return dict(starts=starts, widths=widths, scale=scale, offset=lo, means=means)

        frame_rows = np.arange(frames)
        pos_list, pos_vals, quat_list, quat_vals = [], [], [], []

        mean_lo, mean_hi = pos_means
        if samp_pos:
            q = quantisation(samp_pos_sets, samp_pos)
            values = view.bits(pos, q["starts"], q["widths"], frame_rows, samp_pos_stride)
            values = values * q["scale"] + q["offset"]
            mean = q["means"] * (mean_hi - mean_lo) / 255 + mean_lo
            pos_list.append(to_rig["samp_pos"])
            pos_vals.append(values.reshape(frames, samp_pos, 3) + mean)
            pos = _align(pos + frames * samp_pos_stride, 4)
        if samp_quat:
            q = quantisation(samp_quat_sets, samp_quat)
            values = view.bits(pos, q["starts"], q["widths"], frame_rows, samp_quat_stride)
            values = (values * q["scale"] + q["offset"]).reshape(frames, samp_quat, 3)
            mean = from_tqa(q["means"] * 2 / 255 - 1)
            quat_list.append(to_rig["samp_quat"])
            quat_vals.append(qmul(mean, from_tqa(values)))
            pos = _align(pos + frames * samp_quat_stride, 4)

        if knots:
            knot_frames = view.array("<u2", knots, pos).astype(int)
            pos = _align(pos + 2 * knots, 4)
            f = np.arange(start, start + frames)
            interval = np.clip(np.searchsorted(knot_frames, f, "right") - 1, 0, knots - 2)
            u = (f - knot_frames[interval]) / (
                knot_frames[interval + 1] - knot_frames[interval]
            )
            omu = 1 - u
            pos_basis = np.stack([omu**3, 3 * u * omu**2, 3 * u**2 * omu, u**3], -1)
            quat_basis = np.stack(
                [np.ones_like(u), 1 - omu**3, 3 * u**2 - 2 * u**3, u**3], -1
            )

        if spl_pos:
            q = quantisation(spl_pos_sets, spl_pos)
            stride = spl_pos_stride

            def rows(first):
                values = view.bits(pos, q["starts"], q["widths"], first, stride)
                return (values * q["scale"] + q["offset"]).reshape(-1, spl_pos, 3)

            a = rows(interval)
            b = rows(interval + 1)
            c = rows(knots + interval)
            d = rows(2 * knots - 1 + interval)
            mean = q["means"] * (mean_hi - mean_lo) / 255 + mean_lo
            value = (
                a * pos_basis[:, :1, None]
                + c * pos_basis[:, 1:2, None]
                + d * pos_basis[:, 2:3, None]
                + b * pos_basis[:, 3:, None]
            )
            pos_list.append(to_rig["spl_pos"])
            pos_vals.append(value + mean)
            pos = _align(pos + stride * (3 * knots - 2), 4)

        if spl_quat:
            q = quantisation(spl_quat_key_sets, spl_quat)
            wnegs = view.array(np.uint8, knots * wneg_stride, pos).reshape(knots, wneg_stride)
            wnegs = np.unpackbits(wnegs, axis=1, bitorder="little")[:, :spl_quat].astype(bool)
            pos = _align(pos + knots * wneg_stride, 4)
            keys = view.bits(pos, q["starts"], q["widths"], np.arange(knots), spl_quat_keys_stride)
            keys = (keys * q["scale"] + q["offset"]).reshape(knots, spl_quat, 3)
            key_mean = from_tqa(q["means"] * 2 / 255 - 1)
            pos = _align(pos + knots * spl_quat_keys_stride, 4)
            t = quantisation(spl_quat_tan_sets, spl_quat)
            tan_lo, tan_hi = tan_means
            tan_mean = t["means"] * (tan_hi - tan_lo) / 255 + tan_lo
            tangents = view.bits(
                pos, t["starts"], t["widths"], np.arange(2 * (knots - 1)), spl_quat_tan_stride
            )
            tangents = (tangents * t["scale"] + t["offset"]).reshape(-1, spl_quat, 3)
            tangents = tangents + tan_mean
            pos = _align(pos + 2 * (knots - 1) * spl_quat_tan_stride, 4)

            q0 = from_tqa(keys[interval], wnegs[interval])
            q3 = from_tqa(keys[interval + 1], wnegs[interval + 1])
            w1 = tangents[interval]
            w3 = tangents[knots - 1 + interval]
            q1 = qmul(q0, qexp(w1))
            q2 = qmul(q3, qconj(qexp(w3)))
            w2 = qlog(qmul(qconj(q1), q2))
            value = qmul(
                q0,
                qmul(
                    qexp(w1 * quat_basis[:, 1:2, None]),
                    qmul(qexp(w2 * quat_basis[:, 2:3, None]), qexp(w3 * quat_basis[:, 3:, None])),
                ),
            )
            quat_list.append(to_rig["spl_quat"])
            quat_vals.append(qmul(key_mean, value))

        def join(rows, values, width):
            if not rows:
                return np.zeros(0, int), np.zeros((frames, 0, width))
            return np.concatenate(rows), np.concatenate(values, 1)

        return join(pos_list, pos_vals, 3), join(quat_list, quat_vals, 4)

    def _read_qsa_trajectory(self, view, traj, frames):
        freq, count, flags = view.get("fHH", traj + 8)
        pos_info = np.array(view.get("6f", traj + 16)).reshape(2, 3)
        pos_prec = np.array(view.get("3B", traj + 40), np.int64)
        quat_info = np.array(view.get("6f", traj + 44)).reshape(2, 3)
        quat_ptr, = view.get("I", traj + 76)
        count = min(count, frames)
        if flags & 0xFF:
            starts = np.concatenate([[0], np.cumsum(pos_prec)[:2]])
            stride_bits = int(pos_prec.sum())
            rows = np.arange(count)
            values = np.zeros((count, 3))
            raw = np.frombuffer(view.data, np.uint8)
            for axis in range(3):
                bit = rows * stride_bits + starts[axis]
                byte = traj + 80 + (bit >> 3)
                word = (
                    raw[byte].astype(np.uint32)
                    | raw[byte + 1].astype(np.uint32) << 8
                    | raw[byte + 2].astype(np.uint32) << 16
                    | raw[byte + 3].astype(np.uint32) << 24
                )
                mask = (1 << int(pos_prec[axis])) - 1
                values[:, axis] = (word >> (bit & 7).astype(np.uint32)) & mask
            self.trajectory[:count, 4:7] = values * pos_info[0] + pos_info[1]
        else:
            self.trajectory[:, 4:7] = pos_info[0]
        if flags >> 8:
            keys = view.array("<u2", count * 3, traj + quat_ptr).reshape(count, 3)
            self.trajectory[:count, :4] = from_tqa(keys * quat_info[0] + quat_info[1])
        else:
            self.trajectory[:, :4] = np.array(view.get("4f", traj + 44))


def read_rig(data):
    """The parents and the rest rotations and positions of the bones of a skeleton (MRTR) of Hitman: Absolution's"""
    view = _View(data)
    hierarchy, _, _, _, rotations, positions = view.get("6I", 0x10)
    count, parents = view.get("II", hierarchy)
    return (
        view.array("<i4", count, hierarchy + parents).tolist(),
        view.array("<f4", count * 4, rotations).reshape(count, 4).astype(float),
        view.array("<f4", count * 4, positions).reshape(count, 4)[:, :3].astype(float),
    )


# ------------------------------------------------------------------- the networks


def read_network(data):
    """The clips of an act's network: the reference to the one it starts with, those it repeats, and the one it ends
    with. None for one it has none of."""
    view = _View(data)
    first, second, table = view.get("3I", 0x14)
    clips, looping, transitions = {}, set(), []
    for index in range(first + second):
        offset, = view.get("I", table + 4 * index)
        kind, node = view.get("II", offset + 4)
        if kind == NODE_CLIP:
            flags, _, _, reference = view.get("4I", offset + 0x14)
            clips[node] = reference
            if flags & 0x100:
                looping.add(node)
        elif kind == NODE_TRANSITION:
            transitions.append(view.get("II", offset + 0x14))
    entered = {to for _, to in transitions}
    left = {origin for origin, _ in transitions}
    enter = [node for node in clips if node not in looping and node not in entered]
    leave = [node for node in clips if node not in looping and node not in left and node in entered]
    loops = [node for node in clips if node not in enter[:1] and node not in leave[:1]]
    # What it repeats most comes first, and what it does in between after it.
    loops.sort(key=lambda node: (node not in looping, clips[node]))
    return (
        clips[enter[0]] if enter else None,
        [clips[node] for node in loops],
        clips[leave[0]] if leave else None,
    )


# ---------------------------------------------------------------------- the clips


class Clip:
    """The rotations and positions of every bone of the skeleton, and the root's motion, at FPS frames a second"""

    def __init__(self, rotations, positions, trajectory):
        self.rotations = rotations
        self.positions = positions
        self.trajectory = trajectory

    def __len__(self):
        return len(self.rotations)

    def part(self, begin, end):
        return Clip(self.rotations[begin:end], self.positions[begin:end], self.trajectory[begin:end])


def _blend_rotations(a, b, weight):
    b = np.where((a * b).sum(-1, keepdims=True) < 0, -b, b)
    mixed = a + (b - a) * weight
    return mixed / np.linalg.norm(mixed, axis=-1, keepdims=True)


def read_clip(data, rig):
    parents, rest_rotations, rest_positions = rig
    source = AbsolutionMjba()
    source._read(data, rest_rotations, parents)
    if source.rig_bone_count != len(parents):
        raise AbsolutionError("The clip is of another skeleton, with %d bones" % source.rig_bone_count)
    count = len(source.rotations)
    rotations = np.repeat(rest_rotations[None], count, 0)
    positions = np.repeat(rest_positions[None], count, 0)
    rotations[:, source.bones] = source.rotations
    positions[:, source.bones] = source.positions
    # The root's motion from where it starts.
    turned, moved = source.trajectory[:, :4], source.trajectory[:, 4:7]
    back = qconj(turned[:1])
    turns = qmul(np.broadcast_to(back, turned.shape), turned)
    offsets = np.concatenate([moved - moved[:1], np.zeros((count, 1))], -1)
    moves = qmul(qmul(np.broadcast_to(back, turned.shape), offsets), qconj(np.broadcast_to(back, turned.shape)))
    trajectory = np.concatenate([turns, moves[:, :3], np.zeros((count, 1))], -1)

    # Hitman: Absolution's clips have their own frame rates, such as 11.98.
    seconds = max(count - 1, 1) / source.fps
    frames = max(int(round(seconds * FPS)) + 1, 2)
    at = np.linspace(0, count - 1, frames)
    low = np.floor(at).astype(int)
    high = np.minimum(low + 1, count - 1)
    weight = (at - low)[:, None, None]

    def between(values):
        return values[low] + (values[high] - values[low]) * weight

    return Clip(
        _blend_rotations(rotations[low], rotations[high], weight),
        between(positions),
        np.concatenate(
            [
                _blend_rotations(trajectory[low, :4], trajectory[high, :4], weight[:, 0]),
                between(trajectory[:, None, 4:])[:, 0],
            ],
            -1,
        ),
    )


def join(clips, blend_frames=8):
    """One clip of several, each of which ends in the pose that the next one starts in"""
    parts = []
    origin_turn, origin = np.array([0, 0, 0, 1.0]), np.zeros(3)
    for index, clip in enumerate(clips):
        following = clips[(index + 1) % len(clips)]
        rotations, positions = clip.rotations.copy(), clip.positions.copy()
        if following is not clip:
            frames = min(blend_frames, len(clip))
            weight = (np.arange(1, frames + 1) / frames)[:, None, None]
            rotations[-frames:] = _blend_rotations(rotations[-frames:], following.rotations[:1], weight)
            positions[-frames:] += (following.positions[:1] - positions[-frames:]) * weight
        turns = np.broadcast_to(origin_turn, (len(clip), 4))
        moves = np.concatenate([clip.trajectory[:, 4:7], np.zeros((len(clip), 1))], -1)
        trajectory = clip.trajectory.copy()
        trajectory[:, :4] = qmul(turns, clip.trajectory[:, :4])
        trajectory[:, 4:7] = qmul(qmul(turns, moves), qconj(turns))[:, :3] + origin
        origin_turn, origin = trajectory[-1, :4], trajectory[-1, 4:7]
        # The last frame is the first one of the next clip.
        end = -1 if index + 1 < len(clips) else None
        parts.append(Clip(rotations[:end], positions[:end], trajectory[:end]))
    return Clip(*(np.concatenate([getattr(part, name) for part in parts]) for name in vars(parts[0])))


def _encode_rotations(values):
    return np.clip(np.rint((values + 1.0) * 32767.0), 0, 65535).astype("<u2").reshape(-1, 4)


def _encode_positions(values, scale):
    ints = np.clip(np.rint(values.reshape(-1, 3) / scale), -POSITION_STEPS, POSITION_STEPS - 1).astype(np.int64)
    ints = (ints & 0x1FFFFF).astype(np.uint64)
    return (ints[:, 2] | (ints[:, 1] << np.uint64(21)) | (ints[:, 0] << np.uint64(42))).astype("<u8")


def write_clip(clip):
    """The clip as a MJBA of HITMAN 3's whose only reference is the skeleton"""
    # Every bone but the first, which is where the person is.
    rotations, positions = clip.rotations[:, 1:].copy(), clip.positions[:, 1:]
    for frame in range(1, len(rotations)):
        turned = (rotations[frame] * rotations[frame - 1]).sum(-1) < 0
        rotations[frame, turned] *= -1
    frames, count = rotations.shape[:2]
    rig_count = count + 1
    out = bytearray()

    def align(size, base=0):
        out.extend(PAD * (-(len(out) - base) % size))

    out += struct.pack("<2q12f", 0, -1, 1, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0)
    out += struct.pack("<QII", 0, 0, 0)
    out += struct.pack("<QIII", 0x18, 0, 0, FPS) + PAD * 4
    base = len(out)
    bones_offset = (0x18 + rig_count * 2 + 3) // 4 * 4
    out += struct.pack("<IIQQ", rig_count, count, 0x18, bones_offset)
    out += np.array([0xFFFF, *range(count)], "<u2").tobytes()
    align(4, base)
    out += np.arange(1, rig_count, dtype="<u2").tobytes()
    align(128, base)
    out += SOURCE_HEADER

    encoded = _encode_rotations(rotations).reshape(frames, count, 4)
    static_rotations = (encoded == encoded[:1]).all(axis=(0, 2))
    largest = np.abs(positions).max(axis=(0, 1))
    largest[largest < 1e-6] = 1.0
    scale = np.array(largest * 1.05 / POSITION_STEPS, "<f4").astype(float)
    packed = _encode_positions(positions, scale).reshape(frames, count)
    static_positions = (packed == packed[:1]).all(axis=0)

    anim = len(out)
    out += struct.pack("<fH10x", (frames - 1) / FPS, count)
    out += struct.pack("<IfIII", frames, FPS, 0, 0, frames)
    out += struct.pack("<HH3fB", int(static_rotations.sum()), int(static_positions.sum()), *scale, 0) + PAD * 3
    for static in (static_rotations, static_positions):
        out += np.packbits(static, bitorder="little").tobytes().ljust((count + 63) // 64 * 8, b"\0")
    out += encoded[0, static_rotations].tobytes() + encoded[:, ~static_rotations].tobytes()
    out += packed[0, static_positions].tobytes() + packed[:, ~static_positions].tobytes()
    align(16, base)
    struct.pack_into("<I", out, anim + 24, len(out) - anim - 24)
    out += clip.trajectory.astype("<f4").tobytes()
    return bytes(out)


def convert_act(network, clips, rig):
    """The enter, loop and exit clips of an act"""
    enter, loops, leave = read_network(network) if network else (None, [0], None)
    read = [read_clip(clip, rig) for clip in clips]
    if not loops:
        loops = [index for index in (enter, leave) if index is not None][:1]
    sequence = [read[loops[0]]]
    for index in loops[1:]:
        # Back to the first one after each of the others.
        sequence += [read[index], read[loops[0]]]
    if len(sequence) > 1:
        sequence.pop()
    loop = join(sequence)
    # It repeats, so it ends where it starts, or the person would wander off.
    loop.trajectory[:, 4:7] -= loop.trajectory[-1:, 4:7] * np.linspace(0, 1, len(loop))[:, None]
    still = min(FPS // 3, len(loop))
    return (
        read[enter] if enter is not None else loop.part(0, still),
        loop,
        read[leave] if leave is not None else loop.part(len(loop) - still, len(loop)),
    )


def main(arguments):
    rig_file, list_file, output = arguments
    with open(rig_file, "rb") as file:
        rig = read_rig(file.read())

    def read(path):
        with open(path, "rb") as file:
            return file.read()

    results = []
    with open(list_file, encoding="utf-8") as file:
        lines = [line.rstrip("\r\n") for line in file if line.strip()]
    for line in lines:
        name, network, *clips = line.split("|")
        try:
            act = convert_act(read(network) if network else None, [read(clip) for clip in clips], rig)
            for part, clip in zip(("enter", "loop", "exit"), act):
                with open(os.path.join(output, "%s_%s.MJBA" % (name, part)), "wb") as file:
                    file.write(write_clip(clip))
            results.append("NAVKIT_ACT_CONVERTED %s" % name)
        except (AbsolutionError, OSError, struct.error, ValueError, IndexError, OverflowError) as error:
            results.append("NAVKIT_ACT_FAILED %s %s" % (name, " ".join(str(error).split())))
        print(results[-1], flush=True)
    with open(os.path.join(output, "navkit_converted_acts.txt"), "w", encoding="utf-8") as file:
        file.write("\n".join(results) + "\n")


if __name__ == "__main__":
    main(sys.argv[sys.argv.index("--") + 1 :])

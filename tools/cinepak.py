#!/usr/bin/env python3
"""A small AVI reader and Cinepak decoder (no ffmpeg needed), for Half-Life's media/valve.avi.

read_avi(path) -> (frames, fps, audio): frames is a list of HxWx3 uint8 numpy arrays (RGB),
audio is (pcm bytes, rate, channels, bits) or None.

Cinepak is vector quantisation: each strip carries two codebooks of 256 2x2-pixel entries (V1 and
V4); a 4x4 block is either one V1 entry blown up to 4x4 or four V4 entries, or (in inter frames)
left as it was. Codebooks and pixels carry over from frame to frame. Follows ffmpeg's cinepak.c.
"""
import struct
import numpy as np


def _codebook(cb, chunk_id, data):
    """cb: 256x4x3 int array (2x2 pixels, RGB), updated in place"""
    n = 4 if chunk_id & 0x04 else 6
    p = 0
    flag = mask = 0
    end = len(data)
    for i in range(256):
        if chunk_id & 0x01:
            mask >>= 1
            if not mask:
                if p + 4 > end:
                    break
                flag = struct.unpack_from('>I', data, p)[0]
                p += 4
                mask = 0x80000000
        if not (chunk_id & 0x01) or (flag & mask):
            if p + n > end:
                break
            ys = data[p:p + 4]
            if n == 6:
                u = struct.unpack_from('b', data, p + 4)[0]
                v = struct.unpack_from('b', data, p + 5)[0]
                hu = int(u / 2)   # C division: toward zero
                for k in range(4):
                    y = ys[k]
                    cb[i, k, 0] = min(255, max(0, y + v * 2))
                    cb[i, k, 1] = min(255, max(0, y - hu - v))
                    cb[i, k, 2] = min(255, max(0, y + u * 2))
            else:
                for k in range(4):
                    cb[i, k, :] = ys[k]
            p += n


def _vectors(img, v1, v4, chunk_id, data, x1, y1, x2, y2):
    p = 0
    flag = mask = 0
    end = len(data)
    H, W = img.shape[:2]
    for y in range(y1, y2, 4):
        for x in range(x1, x2, 4):
            if chunk_id & 0x01:
                mask >>= 1
                if not mask:
                    if p + 4 > end:
                        return
                    flag = struct.unpack_from('>I', data, p)[0]
                    p += 4
                    mask = 0x80000000
            if (chunk_id & 0x01) and not (flag & mask):
                continue   # unchanged
            if not (chunk_id & 0x02):
                mask >>= 1
                if not mask:
                    if p + 4 > end:
                        return
                    flag = struct.unpack_from('>I', data, p)[0]
                    p += 4
                    mask = 0x80000000
            if y + 4 > H or x + 4 > W:
                # (partial blocks at the edge: still consume the data)
                if (chunk_id & 0x02) or (~flag & mask):
                    p += 1
                else:
                    p += 4
                continue
            if (chunk_id & 0x02) or (~flag & mask):
                if p >= end:
                    return
                e = v1[data[p]]
                p += 1
                blk = e.reshape(2, 2, 3).repeat(2, axis=0).repeat(2, axis=1)
                img[y:y + 4, x:x + 4] = blk
            else:
                if p + 4 > end:
                    return
                c = [v4[data[p + k]].reshape(2, 2, 3) for k in range(4)]
                p += 4
                img[y:y + 2, x:x + 2] = c[0]
                img[y:y + 2, x + 2:x + 4] = c[1]
                img[y + 2:y + 4, x:x + 2] = c[2]
                img[y + 2:y + 4, x + 2:x + 4] = c[3]


class Cinepak:
    def __init__(self, w, h):
        self.w, self.h = w, h
        self.img = np.zeros((h, w, 3), np.uint8)
        self.cbs = []   # per strip: (v1, v4)

    def decode(self, buf):
        if len(buf) < 10:
            return self.img.copy()
        flags = buf[0]
        nstrips = struct.unpack_from('>H', buf, 8)[0]
        p = 10
        y0 = 0
        for i in range(nstrips):
            if p + 12 > len(buf):
                break
            ssize = (buf[p + 1] << 16) | (buf[p + 2] << 8) | buf[p + 3]
            sh = struct.unpack_from('>H', buf, p + 8)[0]
            sy1, sy2 = y0, y0 + sh
            while len(self.cbs) <= i:
                self.cbs.append((np.zeros((256, 4, 3), np.int32), np.zeros((256, 4, 3), np.int32)))
            if i > 0 and not (flags & 0x01):
                self.cbs[i][0][:] = self.cbs[i - 1][0]
                self.cbs[i][1][:] = self.cbs[i - 1][1]
            v1, v4 = self.cbs[i]
            sdata = buf[p + 12:p + ssize]
            q = 0
            while q + 4 <= len(sdata):
                cid = sdata[q]
                csz = ((sdata[q + 1] << 16) | (sdata[q + 2] << 8) | sdata[q + 3]) - 4
                q += 4
                body = sdata[q:q + csz]
                if cid in (0x20, 0x21, 0x24, 0x25):
                    _codebook(v4, cid, body)
                elif cid in (0x22, 0x23, 0x26, 0x27):
                    _codebook(v1, cid, body)
                elif cid in (0x30, 0x31, 0x32):
                    _vectors(self.img, v1.astype(np.uint8), v4.astype(np.uint8), cid, body, 0, sy1, self.w, min(sy2, self.h))
                    break
                q += csz
            y0 = sy2
            p += ssize
        return self.img.copy()


def _chunks(d, p, end):
    while p + 8 <= end:
        cid = d[p:p + 4]
        sz = struct.unpack_from('<I', d, p + 4)[0]
        yield cid, p + 8, sz
        p += 8 + sz + (sz & 1)


def read_avi(path):
    d = open(path, 'rb').read()
    if d[:4] != b'RIFF' or d[8:12] != b'AVI ':
        raise ValueError('not an AVI file')
    fps, w, h, handler = 15.0, 0, 0, b''
    afmt = None
    vids, auds = [], []
    stream_types = []

    def walk(p, end):
        nonlocal fps, w, h, handler, afmt
        for cid, body, sz in _chunks(d, p, end):
            if cid == b'LIST':
                kind = d[body:body + 4]
                walk(body + 4, body + sz)
            elif cid == b'avih':
                us = struct.unpack_from('<I', d, body)[0]
                if us:
                    fps = 1e6 / us
            elif cid == b'strh':
                stream_types.append(d[body:body + 4])
                if d[body:body + 4] == b'vids':
                    handler = d[body + 4:body + 8]
                    scale, rate = struct.unpack_from('<II', d, body + 20)
                    if scale:
                        fps = rate / scale
            elif cid == b'strf':
                if stream_types and stream_types[-1] == b'vids':
                    w, h = struct.unpack_from('<ii', d, body + 4)
                    h = abs(h)
                elif stream_types and stream_types[-1] == b'auds':
                    fmt, ch, rate = struct.unpack_from('<HHI', d, body)
                    bits = struct.unpack_from('<H', d, body + 14)[0]
                    afmt = (fmt, ch, rate, bits)
            elif cid[2:] in (b'dc', b'db'):
                vids.append(d[body:body + sz])
            elif cid[2:] == b'wb':
                auds.append(d[body:body + sz])
    walk(12, len(d))
    if handler.lower() != b'cvid':
        raise ValueError('video is not Cinepak (%r)' % handler)
    dec = Cinepak(w, h)
    frames = [dec.decode(v) for v in vids]
    audio = None
    if afmt and afmt[0] == 1 and auds:
        audio = (b''.join(auds), afmt[2], afmt[1], afmt[3])
    return frames, fps, audio

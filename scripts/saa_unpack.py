import os
import struct

KNOWN_FILENAMES = [
    "ar_stats.dat", "carmods.dat", "clothes.dat", "default.dat", "default.ide",
    "fonts.dat", "furnitur.dat", "gta.dat", "handling.cfg", "LOADSCS.txd",
    "logo.png", "main.scm", "melee.dat", "object.dat", "ped.dat", "pedgrp.dat",
    "peds.ide", "pedstats.dat", "plants.dat", "popcycle.dat", "procobj.dat",
    "props.ide", "LAn2.ide", "LAw2.ide", "LAxref.ide", "shopping.dat",
    "statdisp.dat", "stream.ini", "surfarea.dat", "surface.dat", "surfaud.dat",
    "surfinfo.dat", "timecyc.aaa", "timecyc.dat", "tracks.dat", "tracks2.dat",
    "tracks3.dat", "tracks4.dat", "vehicle.txd", "vehicles.ide", "water.dat",
    "water1.dat", "weapon.dat", "animgrp.dat", "cuts.ide", "samp.ide",
    "custom.ide", "SAMP.img", "mouse.png", "script.img", "script\\script.img",
    "data/script/script.img", "samp.scm",
    "maps/country/countn2.ide", "maps/country/countrye.ide", "maps/country/countryn.ide",
    "maps/country/countrys.ide", "maps/country/countryw.ide", "maps/generic/barriers.ide",
    "maps/generic/dynamic.ide", "maps/generic/dynamic2.ide", "maps/generic/multiobj.ide",
    "maps/generic/procobj.ide", "maps/generic/vegepart.ide", "maps/interior/gen_int1.ide",
    "maps/interior/gen_int2.ide", "maps/interior/gen_int3.ide", "maps/interior/gen_int4.ide",
    "maps/interior/gen_int5.ide", "maps/interior/gen_intb.ide", "maps/interior/int_cont.ide",
    "maps/interior/int_la.ide", "maps/interior/int_sf.ide", "maps/interior/int_veg.ide",
    "maps/interior/propext.ide", "maps/interior/props.ide", "maps/interior/props2.ide",
    "maps/interior/savehous.ide", "maps/interior/stadint.ide", "maps/la/lae.ide",
    "maps/la/lae2.ide", "maps/la/lahills.ide", "maps/la/lan.ide", "maps/la/lan2.ide",
    "maps/la/las.ide", "maps/la/las2.ide", "maps/la/law.ide", "maps/la/law2.ide",
    "maps/la/laxref.ide", "maps/leveldes/leveldes.ide", "maps/leveldes/levelmap.ide",
    "maps/leveldes/seabed.ide", "maps/sf/sfe.ide", "maps/sf/sfn.ide",
    "maps/sf/sfs.ide", "maps/sf/sfw.ide", "maps/sf/sfxref.ide", "maps/txd.ide",
    "maps/vegas/vegepart.ide", "maps/vegas/vegaxref.ide", "maps/vegas/vegase.ide",
    "maps/vegas/vegasn.ide", "maps/vegas/vegass.ide", "maps/vegas/vegasw.ide",
    "maps/veh_mods/veh_mods.ide"
]

def u32(val: int) -> int:
    return val & 0xFFFFFFFF

def jenkins_lookup2(name: str) -> int:
    data = name.lower().encode("ascii", errors="ignore")
    length = len(data)
    a = b = 0x9E3779B9
    c = 0x12345678
    idx = 0

    def mix(a, b, c):
        a = u32((a - b - c) ^ (c >> 13))
        b = u32((b - c - a) ^ (a << 8))
        c = u32((c - a - b) ^ (b >> 13))
        a = u32((a - b - c) ^ (c >> 12))
        b = u32((b - c - a) ^ (a << 16))
        c = u32((c - a - b) ^ (b >> 5))
        a = u32((a - b - c) ^ (c >> 3))
        b = u32((b - c - a) ^ (a << 10))
        c = u32((c - a - b) ^ (b >> 15))
        return a, b, c

    while length - idx >= 12:
        k0, k1, k2 = struct.unpack_from("<III", data, idx)
        a = u32(a + k0)
        b = u32(b + k1)
        c = u32(c + k2)
        a, b, c = mix(a, b, c)
        idx += 12

    c = u32(c + length)
    rem = length - idx
    if rem >= 11: c = u32(c + (data[idx + 10] << 24))
    if rem >= 10: c = u32(c + (data[idx + 9] << 16))
    if rem >= 9:  c = u32(c + (data[idx + 8] << 8))
    if rem >= 8:  b = u32(b + (data[idx + 7] << 24))
    if rem >= 7:  b = u32(b + (data[idx + 6] << 16))
    if rem >= 6:  b = u32(b + (data[idx + 5] << 8))
    if rem >= 5:  b = u32(b + data[idx + 4])
    if rem >= 4:  a = u32(a + (data[idx + 3] << 24))
    if rem >= 3:  a = u32(a + (data[idx + 2] << 16))
    if rem >= 2:  a = u32(a + (data[idx + 1] << 8))
    if rem >= 1:  a = u32(a + data[idx])

    a, b, c = mix(a, b, c)
    return c

def xtea_decrypt_buffer(buf: bytearray, key: list[int]) -> bytearray:
    k = list(key)
    for offset in range(0, len(buf), 8):
        v0, v1 = struct.unpack_from("<II", buf, offset)
        orig0, orig1 = v0, v1
        s = 0xC6EF3720
        for _ in range(32):
            v1 = u32(v1 - (u32(s + k[(s >> 11) & 3]) ^ u32(v0 + (u32(v0 << 4) ^ (v0 >> 5)))))
            s = u32(s - 0x9E3779B9)
            v0 = u32(v0 - (u32(s + k[s & 3]) ^ u32(v1 + (u32(v1 << 4) ^ (v1 >> 5)))))
        struct.pack_into("<II", buf, offset, v0, v1)
        k[0] ^= orig0
        k[1] ^= orig1
        k[2] ^= orig0
        k[3] ^= orig1
    return buf

def decrypt_descriptor(entry_0: int, entry_1: int) -> tuple[int, int]:
    rot = ((entry_1 ^ 0xC107FFFF) >> 19) | u32((entry_1 ^ 0x3D3E7) << 13)
    desc = u32(entry_0 ^ rot)
    return desc & 0xFF, desc >> 8

def unpack_saa(saa_path: str, out_dir: str):
    hash_map = {jenkins_lookup2(name): name for name in KNOWN_FILENAMES}
    hash_map[0xA848B69A] = "file_hashes.bin"

    with open(saa_path, "rb") as f:
        archive_data = f.read()

    total_size = len(archive_data)
    magic, hdr_key = struct.unpack_from("<II", archive_data, 248)
    dec_magic = magic ^ hdr_key

    if (dec_magic & 0xFFFFF) != 0x83433 or (dec_magic & 0x700000) != 0x200000:
        raise ValueError(f"Неверная сигнатура заголовка: {hex(dec_magic)}")

    first_idx = (hdr_key >> 5) & 0xFF
    toc_offset = total_size - 128 - 2048
    toc_raw = bytearray(archive_data[toc_offset : toc_offset + 2048])

    toc_key = [
        0x0A40EAB9 ^ 0xAAAAAAAA,
        0x23011FA3 ^ 0xAAAAAAAA,
        0x6446EAB0 ^ 0xAAAAAAAA,
        0x8050AF78 ^ 0xAAAAAAAA,
    ]
    toc_dec = xtea_decrypt_buffer(toc_raw, toc_key)

    next_by_prev = {}
    for toc_slot in range(256):
        name_hash, packed_desc = struct.unpack_from("<II", toc_dec, toc_slot * 8)
        prev_slot, file_size = decrypt_descriptor(name_hash, packed_desc)
        if prev_slot != toc_slot and 0 < file_size < toc_offset:
            next_by_prev[prev_slot] = (toc_slot, name_hash, file_size)

    os.makedirs(out_dir, exist_ok=True)
    data_offset = 256
    cur_prev = first_idx
    count = 0

    while cur_prev in next_by_prev:
        toc_slot, name_hash, file_size = next_by_prev[cur_prev]
        aligned_size = (file_size + 2047) & ~2047

        key_offset = name_hash % 2032
        file_key = list(struct.unpack_from("<IIII", toc_dec, key_offset))

        enc_chunk = bytearray(archive_data[data_offset : data_offset + aligned_size])
        dec_chunk = xtea_decrypt_buffer(enc_chunk, file_key)[:file_size]

        count += 1
        rel_name = hash_map.get(name_hash, f"unknown_{count:02d}_slot{toc_slot:03d}_{name_hash:08X}.bin")
        out_path = os.path.join(out_dir, rel_name.replace("/", os.sep).replace("\\", os.sep))
        os.makedirs(os.path.dirname(out_path), exist_ok=True)

        with open(out_path, "wb") as out_f:
            out_f.write(dec_chunk)

        print(f"[{count:02d}] {rel_name} ({file_size} байт)")

        data_offset += aligned_size
        cur_prev = toc_slot

    print(f"\nГотово! Успешно распаковано файлов: {count}")

if __name__ == "__main__":
    unpack_saa("samp.saa", "unpacked_saa")

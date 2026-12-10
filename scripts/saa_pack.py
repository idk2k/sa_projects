import os
import random
import struct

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

def xtea_encrypt_buffer(buf: bytearray, key: list[int]) -> bytearray:
    """Обратное шифрование XTEA с мутацией ключа по шифротексту"""
    k = list(key)
    for offset in range(0, len(buf), 8):
        v0, v1 = struct.unpack_from("<II", buf, offset)
        s = 0
        for _ in range(32):
            v0 = u32(v0 + (u32(s + k[s & 3]) ^ u32(v1 + (u32(v1 << 4) ^ (v1 >> 5)))))
            s = u32(s + 0x9E3779B9)
            v1 = u32(v1 + (u32(s + k[(s >> 11) & 3]) ^ u32(v0 + (u32(v0 << 4) ^ (v0 >> 5)))))

        struct.pack_into("<II", buf, offset, v0, v1)
        # Мутируем ключ полученным шифротекстом (как при расшифровке)
        k[0] ^= v0
        k[1] ^= v1
        k[2] ^= v0
        k[3] ^= v1
    return buf

def encrypt_descriptor(name_hash: int, prev_slot: int, file_size: int) -> int:
    """Точная обратная упаковка дескриптора записи TOC"""
    desc = u32((file_size << 8) | (prev_slot & 0xFF))
    x = u32(desc ^ name_hash)

    # Восстанавливаем старшие 13 бит и младшие 19 бит entry_1 без двойного сдвига
    high_13 = ((x & 0x1FFF) ^ (0xC107FFFF >> 19)) & 0x1FFF
    low_19 = ((x >> 13) ^ 0x3D3E7) & 0x7FFFF
    return u32((high_13 << 19) | low_19)


def pack_saa(in_dir: str, out_saa_path: str):
    # Собираем список файлов из папки
    files_to_pack = []
    for root, _, files in os.walk(in_dir):
        for fname in files:
            full_path = os.path.join(root, fname)
            rel_path = os.path.relpath(full_path, in_dir).replace("\\", "/")
            if rel_path.lower() == "file_hashes.bin":
                name_hash = 0xA848B69A
            else:
                name_hash = jenkins_lookup2(rel_path)
            with open(full_path, "rb") as f:
                raw_bytes = f.read()
            files_to_pack.append((rel_path, name_hash, raw_bytes))

    if len(files_to_pack) > 255:
        raise ValueError("В архиве SAA2 не может быть больше 255 файлов")

    # Выбираем случайные уникальные слоты в TOC (0..255)
    all_slots = list(range(256))
    random.shuffle(all_slots)
    first_idx = all_slots[0]
    used_slots = all_slots[1 : 1 + len(files_to_pack)]

    # 1. Формируем 256-байтный заголовок (248 байт padding + 8 байт magic/hdr_key)
    header = bytearray(b"SAA2\x16\x00\x00\x00" + os.urandom(240))
    hdr_key = ((random.randint(0, 0xFFFFFF) << 13) | (first_idx << 5) | random.randint(0, 31)) & 0xFFFFFFFF
    dec_magic = 0x40283433
    magic = dec_magic ^ hdr_key
    header += struct.pack("<II", magic, hdr_key)

    # 2. Заполняем открытую таблицу TOC (2048 байт)
    toc_plain = bytearray(2048)
    for i in range(256):
        # Пустые слоты имеют prev_slot == i и file_size == 0
        dummy_hash = random.randint(1, 0xFFFFFFFF)
        dummy_desc = encrypt_descriptor(dummy_hash, i, 0)
        struct.pack_into("<II", toc_plain, i * 8, dummy_hash, dummy_desc)

    prev_slot = first_idx
    for idx, (rel_path, name_hash, raw_bytes) in enumerate(files_to_pack):
        slot = used_slots[idx]
        packed_desc = encrypt_descriptor(name_hash, prev_slot, len(raw_bytes))
        struct.pack_into("<II", toc_plain, slot * 8, name_hash, packed_desc)
        prev_slot = slot

    # 3. Шифруем каждый файл его 16-байтным ключом из открытой таблицы toc_plain
    encrypted_body = bytearray()
    prev_slot = first_idx
    for idx, (rel_path, name_hash, raw_bytes) in enumerate(files_to_pack):
        slot = used_slots[idx]
        key_offset = name_hash % 2032
        file_key = list(struct.unpack_from("<IIII", toc_plain, key_offset))

        aligned_size = (len(raw_bytes) + 2047) & ~2047
        padded_chunk = bytearray(raw_bytes) + bytearray(aligned_size - len(raw_bytes))
        encrypted_body += xtea_encrypt_buffer(padded_chunk, file_key)
        print(f"Упакован [{idx+1:02d}] slot={slot:03d}: {rel_path} ({len(raw_bytes)} байт)")

    # 4. Шифруем саму таблицу TOC ключом R5 и добавляем 128 байт заглушки подписи
    toc_key = [
        0x0A40EAB9 ^ 0xAAAAAAAA,
        0x23011FA3 ^ 0xAAAAAAAA,
        0x6446EAB0 ^ 0xAAAAAAAA,
        0x8050AF78 ^ 0xAAAAAAAA,
    ]
    toc_encrypted = xtea_encrypt_buffer(toc_plain, toc_key)
    fake_rsa_sig = os.urandom(128)

    with open(out_saa_path, "wb") as out_f:
        out_f.write(header)
        out_f.write(encrypted_body)
        out_f.write(toc_encrypted)
        out_f.write(fake_rsa_sig)

    print(f"\nГотово! Собран архив {out_saa_path} ({os.path.getsize(out_saa_path)} байт)")

if __name__ == "__main__":
    pack_saa("unpacked_saa", "samp_repacked.saa")

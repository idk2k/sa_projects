import struct
import tkinter as tk
from tkinter import filedialog, messagebox

RW_STRUCT = 0x01
RW_EXTENSION = 0x03
RW_TEXTURE_NATIVE = 0x15
RW_TEXTURE_DICT = 0x16


def unpack_rgb565(c):
    r = ((c >> 11) & 0x1F) * 255 // 31
    g = ((c >> 5) & 0x3F) * 255 // 63
    b = (c & 0x1F) * 255 // 31
    return r, g, b


def decode_dxt(raw, w, h, dxt_type):
    out = bytearray(w * h * 4)
    block_size = 8 if dxt_type == 1 else 16
    offset = 0

    for by in range(0, h, 4):
        for bx in range(0, w, 4):
            if offset + block_size > len(raw):
                break
            alpha_block = raw[offset : offset + 8] if dxt_type in (3, 5) else None
            color_offset = offset if dxt_type == 1 else offset + 8

            c0, c1, code = struct.unpack_from("<HHI", raw, color_offset)
            r0, g0, b0 = unpack_rgb565(c0)
            r1, g1, b1 = unpack_rgb565(c1)

            if c0 > c1 or dxt_type != 1:
                colors = [
                    (r0, g0, b0, 255),
                    (r1, g1, b1, 255),
                    ((2 * r0 + r1) // 3, (2 * g0 + g1) // 3, (2 * b0 + b1) // 3, 255),
                    ((r0 + 2 * r1) // 3, (g0 + 2 * g1) // 3, (b0 + 2 * b1) // 3, 255),
                ]
            else:
                colors = [
                    (r0, g0, b0, 255),
                    (r1, g1, b1, 255),
                    ((r0 + r1) // 2, (g0 + g1) // 2, (b0 + b1) // 2, 255),
                    (0, 0, 0, 0),
                ]

            if dxt_type == 5:
                a0, a1 = alpha_block[0], alpha_block[1]
                a_bits = int.from_bytes(alpha_block[2:8], "little")
                if a0 > a1:
                    alphas = [a0, a1] + [((7 - i) * a0 + i * a1) // 7 for i in range(1, 7)]
                else:
                    alphas = [a0, a1] + [((5 - i) * a0 + i * a1) // 5 for i in range(1, 5)] + [0, 255]

            for py in range(4):
                for px in range(4):
                    if bx + px >= w or by + py >= h:
                        continue
                    idx = py * 4 + px
                    r, g, b, a = colors[(code >> (2 * idx)) & 0x03]
                    if dxt_type == 3:
                        a = ((alpha_block[idx // 2] >> (4 * (idx % 2))) & 0x0F) * 17
                    elif dxt_type == 5:
                        a = alphas[(a_bits >> (3 * idx)) & 0x07]

                    dst = ((by + py) * w + (bx + px)) * 4
                    out[dst : dst + 4] = bytes((r, g, b, a))
            offset += block_size
    return out


def rgba_to_photoimage(rgba, w, h):
    img = tk.PhotoImage(width=w, height=h)
    rows = []
    for y in range(h):
        row_colors = []
        row_start = y * w * 4
        for x in range(w):
            i = row_start + x * 4
            r, g, b, a = rgba[i], rgba[i + 1], rgba[i + 2], rgba[i + 3]
            if a < 255:
                bg = 43 if ((x // 8 + y // 8) % 2 == 0) else 60
                r = (r * a + bg * (255 - a)) // 255
                g = (g * a + bg * (255 - a)) // 255
                b = (b * a + bg * (255 - a)) // 255
            row_colors.append(f"#{r:02x}{g:02x}{b:02x}")
        rows.append("{" + " ".join(row_colors) + "}")
    img.put(" ".join(rows))
    return img


def save_tga(filepath, rgba, w, h):
    # Сохраняет несжатый 32-bit BGRA TGA (top-to-bottom)
    header = struct.pack("<BBBHHBHHHHBB", 0, 0, 2, 0, 0, 0, 0, 0, w, h, 32, 0x28)
    bgra = bytearray(len(rgba))
    for i in range(0, len(rgba), 4):
        bgra[i], bgra[i + 1], bgra[i + 2], bgra[i + 3] = rgba[i + 2], rgba[i + 1], rgba[i], rgba[i + 3]
    with open(filepath, "wb") as f:
        f.write(header)
        f.write(bgra)


def save_bmp(filepath, rgba, w, h):
    # Сохраняет несжатый 32-bit BGRA BMP (bottom-to-top)
    row_size = w * 4
    pixel_data_size = row_size * h
    file_size = 54 + pixel_data_size

    # Заголовок файла (14 байт) + заголовок изображения BITMAPINFOHEADER (40 байт)
    header = struct.pack(
        "<2sIHHI IIIHHIIIIII",
        b"BM", file_size, 0, 0, 54,
        40, w, h, 1, 32, 0, pixel_data_size, 2835, 2835, 0, 0
    )

    bgra = bytearray(pixel_data_size)
    for y in range(h):
        src_y = h - 1 - y  # В BMP строки идут снизу вверх
        for x in range(w):
            s = (src_y * w + x) * 4
            d = (y * w + x) * 4
            bgra[d], bgra[d + 1], bgra[d + 2], bgra[d + 3] = rgba[s + 2], rgba[s + 1], rgba[s], rgba[s + 3]

    with open(filepath, "wb") as f:
        f.write(header)
        f.write(bgra)


def load_bmp(filepath):
    # Читает несжатый 24-bit или 32-bit BMP -> возвращает (rgba, w, h)
    with open(filepath, "rb") as f:
        data = f.read()

    if data[:2] != b"BM":
        raise ValueError("Файл не является корректным BMP.")

    pix_offset = struct.unpack_from("<I", data, 10)[0]
    w, h_raw, planes, bpp, compression = struct.unpack_from("<iiHHI", data, 18)

    if compression not in (0, 3) or bpp not in (24, 32):
        raise ValueError("Поддерживаются только несжатые 24-bit или 32-bit BMP.")

    top_to_bottom = h_raw < 0
    h = abs(h_raw)
    bytes_pp = bpp // 8
    # Строки в BMP выравниваются по границе 4 байт
    stride = ((w * bpp + 31) // 32) * 4
    rgba = bytearray(w * h * 4)

    for y in range(h):
        src_y = y if top_to_bottom else (h - 1 - y)
        row_start = pix_offset + src_y * stride
        for x in range(w):
            s = row_start + x * bytes_pp
            d = (y * w + x) * 4
            b, g, r = data[s], data[s + 1], data[s + 2]
            a = data[s + 3] if bpp == 32 else 255
            rgba[d], rgba[d + 1], rgba[d + 2], rgba[d + 3] = r, g, b, a

    return rgba, w, h


def load_tga(filepath):
    # Читает несжатый 24-bit или 32-bit TGA -> возвращает (rgba, w, h)
    with open(filepath, "rb") as f:
        data = f.read()
    id_len, cmap_type, img_type = struct.unpack_from("<BBB", data, 0)
    if img_type != 2 or cmap_type != 0:
        raise ValueError("Поддерживается только несжатый RGB/RGBA TGA (Image Type 2).")

    w, h, bpp, desc = struct.unpack_from("<HHBB", data, 12)
    if bpp not in (24, 32):
        raise ValueError("TGA должен быть 24-битным или 32-битным.")

    top_to_bottom = bool(desc & 0x20)
    pix_offset = 18 + id_len
    bytes_pp = bpp // 8
    rgba = bytearray(w * h * 4)

    for y in range(h):
        src_y = y if top_to_bottom else (h - 1 - y)
        for x in range(w):
            s = pix_offset + (src_y * w + x) * bytes_pp
            d = (y * w + x) * 4
            b, g, r = data[s], data[s + 1], data[s + 2]
            a = data[s + 3] if bpp == 32 else 255
            rgba[d], rgba[d + 1], rgba[d + 2], rgba[d + 3] = r, g, b, a
    return rgba, w, h



class SimpleTXDEditor:
    def __init__(self, root):
        self.root = root
        self.root.title("SA-MP TXD Viewer & Editor (Zero Dependencies)")
        self.root.geometry("760x480")
        self.textures = []
        self.rw_version = 0x1803FFFF  # Версия GTA:SA по умолчанию

        # Панель кнопок
        top = tk.Frame(root)
        top.pack(fill=tk.X, padx=5, pady=5)
        tk.Button(top, text="Открыть .TXD", command=self.open_file).pack(side=tk.LEFT, padx=2)
        tk.Button(top, text="Сохранить .TXD", command=self.save_txd).pack(side=tk.LEFT, padx=2)
        # В методе __init__ замените две кнопки экспорта/замены на эти:
        tk.Button(top, text="Экспорт (.BMP/.TGA)", command=self.export_image).pack(side=tk.LEFT, padx=8)
        tk.Button(top, text="Заменить (.BMP/.TGA)", command=self.replace_image).pack(side=tk.LEFT, padx=2)


        self.info_label = tk.Label(root, text="Файл не загружен", fg="gray", anchor="w")
        self.info_label.pack(fill=tk.X, padx=8)

        # Основная область
        main = tk.Frame(root)
        main.pack(fill=tk.BOTH, expand=True, padx=5, pady=5)

        self.listbox = tk.Listbox(main, width=30)
        self.listbox.pack(side=tk.LEFT, fill=tk.Y)
        self.listbox.bind("<<ListboxSelect>>", self.on_select)

        self.canvas = tk.Canvas(main, bg="#2b2b2b")
        self.canvas.pack(side=tk.RIGHT, fill=tk.BOTH, expand=True)

    def read_header(self, data, offset):
        if offset + 12 > len(data):
            return None, 0, 0
        return struct.unpack_from("<III", data, offset)

    def open_file(self):
        path = filedialog.askopenfilename(filetypes=[("RenderWare TXD", "*.txd")])
        if not path:
            return
        with open(path, "rb") as f:
            data = f.read()

        try:
            self.textures = self.parse_txd(data)
            self.refresh_list()
            self.info_label.config(text=f"Загружено текстур: {len(self.textures)}")
        except Exception as e:
            messagebox.showerror("Ошибка чтения", str(e))

    def refresh_list(self, select_idx=0):
        self.listbox.delete(0, tk.END)
        for t in self.textures:
            self.listbox.insert(tk.END, t["name"])
        if self.textures:
            self.listbox.select_set(select_idx)
            self.on_select(None)

    def parse_txd(self, data):
        c_type, c_size, c_ver = self.read_header(data, 0)
        if c_type != RW_TEXTURE_DICT:
            raise ValueError("Некорректный файл RenderWare TXD.")
        self.rw_version = c_ver

        textures = []
        offset, end = 12, 12 + c_size
        while offset < end:
            c_type, c_size, _ = self.read_header(data, offset)
            if c_type is None:
                break
            if c_type == RW_TEXTURE_NATIVE:
                raw_chunk = data[offset : offset + 12 + c_size]
                tex = self.parse_native(data, offset + 12, raw_chunk)
                if tex:
                    textures.append(tex)
            offset += 12 + c_size
        return textures

    def parse_native(self, data, start, raw_chunk):
        c_type, _, _ = self.read_header(data, start)
        if c_type != RW_STRUCT:
            return None

        pos = start + 12
        if struct.unpack_from("<I", data, pos)[0] != 9:  # GTA:SA PC
            return None

        filter_flags = struct.unpack_from("<I", data, pos + 4)[0]
        name = data[pos + 8 : pos + 40].split(b"\x00", 1)[0].decode("latin-1", errors="ignore")
        alpha_name = data[pos + 40 : pos + 72].split(b"\x00", 1)[0].decode("latin-1", errors="ignore")
        raster_fmt, fourcc = struct.unpack_from("<II", data, pos + 72)
        w, h, depth, mips, _, _ = struct.unpack_from("<HHBBBB", data, pos + 80)

        pix_off = pos + 88 + (1024 if raster_fmt & 0x2000 else 0)
        data_size = struct.unpack_from("<I", data, pix_off)[0]
        raw = data[pix_off + 4 : pix_off + 4 + data_size]

        fourcc_str = struct.pack("<I", fourcc).decode("ascii", errors="ignore").strip("\x00")
        return {
            "name": name or "unnamed",
            "alpha_name": alpha_name,
            "filter_flags": filter_flags,
            "raw": raw,
            "w": w,
            "h": h,
            "depth": depth,
            "fourcc": fourcc,
            "info": f"{name} | {w}x{h} | {fourcc_str or f'{depth}-bit'} | Mips: {mips}",
            "rgba": None,
            "tk_img": None,
            "raw_chunk": raw_chunk,  # Оригинальный кусок файла (если текстуру не меняли)
        }

    def get_rgba(self, tex):
        if tex["rgba"] is not None:
            return tex["rgba"]

        raw, w, h, fourcc, depth = tex["raw"], tex["w"], tex["h"], tex["fourcc"], tex["depth"]
        if fourcc == 0x31545844:
            rgba = decode_dxt(raw, w, h, 1)
        elif fourcc == 0x33545844:
            rgba = decode_dxt(raw, w, h, 3)
        elif fourcc == 0x35545844:
            rgba = decode_dxt(raw, w, h, 5)
        elif depth == 32:
            rgba = bytearray(w * h * 4)
            for i in range(0, min(len(raw), len(rgba)), 4):
                rgba[i], rgba[i + 1], rgba[i + 2], rgba[i + 3] = raw[i + 2], raw[i + 1], raw[i], raw[i + 3]
        elif depth == 24:
            rgba = bytearray(w * h * 4)
            for p in range(w * h):
                s, d = p * 3, p * 4
                if s + 2 < len(raw):
                    rgba[d], rgba[d + 1], rgba[d + 2], rgba[d + 3] = raw[s + 2], raw[s + 1], raw[s], 255
        else:
            rgba = bytearray(w * h * 4)

        tex["rgba"] = rgba
        return rgba

    def on_select(self, _):
        sel = self.listbox.curselection()
        if not sel:
            return
        tex = self.textures[sel[0]]
        self.info_label.config(text=tex["info"])

        if tex["tk_img"] is None:
            rgba = self.get_rgba(tex)
            tex["tk_img"] = rgba_to_photoimage(rgba, tex["w"], tex["h"])

        self.canvas.delete("all")
        self.canvas.create_image(10, 10, anchor=tk.NW, image=tex["tk_img"])

    def export_tga(self):
        sel = self.listbox.curselection()
        if not sel:
            messagebox.showinfo("Инфо", "Выберите текстуру из списка.")
            return
        tex = self.textures[sel[0]]
        path = filedialog.asksaveasfilename(
            defaultextension=".tga",
            initialfile=f"{tex['name']}.tga",
            filetypes=[("Targa Image", "*.tga")],
        )
        if not path:
            return
        rgba = self.get_rgba(tex)
        save_tga(path, rgba, tex["w"], tex["h"])
        messagebox.showinfo("Готово", f"Текстура сохранена в:\n{path}")

    def replace_from_tga(self):
        sel = self.listbox.curselection()
        if not sel:
            messagebox.showinfo("Инфо", "Выберите текстуру для замены.")
            return
        idx = sel[0]
        tex = self.textures[idx]

        path = filedialog.askopenfilename(filetypes=[("Targa Image", "*.tga")])
        if not path:
            return

        try:
            rgba, w, h = load_tga(path)
        except Exception as e:
            messagebox.showerror("Ошибка TGA", str(e))
            return

        # Переводим RGBA в 32-bit BGRA для GTA:SA Direct3D 9
        bgra = bytearray(len(rgba))
        for i in range(0, len(rgba), 4):
            bgra[i], bgra[i + 1], bgra[i + 2], bgra[i + 3] = rgba[i + 2], rgba[i + 1], rgba[i], rgba[i + 3]

        tex["w"], tex["h"] = w, h
        tex["depth"] = 32
        tex["fourcc"] = 0
        tex["raw"] = bytes(bgra)
        tex["rgba"] = rgba
        tex["tk_img"] = rgba_to_photoimage(rgba, w, h)
        tex["info"] = f"{tex['name']} | {w}x{h} | 32-bit BGRA (Изменено)"
        tex["raw_chunk"] = self.build_texture_native(tex)

        self.refresh_list(idx)


    def export_image(self):
        sel = self.listbox.curselection()
        if not sel:
            messagebox.showinfo("Info", "Выберите текстуру из списка.")
            return
        tex = self.textures[sel[0]]
        path = filedialog.asksaveasfilename(
            defaultextension=".bmp",
            initialfile=f"{tex['name']}.bmp",
            filetypes=[("Bitmap Image", "*.bmp"), ("Targa Image", "*.tga")],
        )
        if not path:
            return
        rgba = self.get_rgba(tex)
        if path.lower().endswith(".tga"):
            save_tga(path, rgba, tex["w"], tex["h"])
        else:
            save_bmp(path, rgba, tex["w"], tex["h"])
        messagebox.showinfo("Done!", f"Texture saved in:\n{path}")

    def replace_image(self):
        sel = self.listbox.curselection()
        if not sel:
            messagebox.showinfo("Info", "Choose texture for replace.")
            return
        idx = sel[0]
        tex = self.textures[idx]

        path = filedialog.askopenfilename(
            filetypes=[("Images (BMP, TGA)", "*.bmp *.tga"), ("Bitmap", "*.bmp"), ("Targa", "*.tga")]
        )
        if not path:
            return

        try:
            if path.lower().endswith(".tga"):
                rgba, w, h = load_tga(path)
            else:
                rgba, w, h = load_bmp(path)
        except Exception as e:
            messagebox.showerror("Image error", str(e))
            return

        # Transform RGBA в 32-bit BGRA for GTA:SA Direct3D 9
        bgra = bytearray(len(rgba))
        for i in range(0, len(rgba), 4):
            bgra[i], bgra[i + 1], bgra[i + 2], bgra[i + 3] = rgba[i + 2], rgba[i + 1], rgba[i], rgba[i + 3]

        tex["w"], tex["h"] = w, h
        tex["depth"] = 32
        tex["fourcc"] = 0
        tex["raw"] = bytes(bgra)
        tex["rgba"] = rgba
        tex["tk_img"] = rgba_to_photoimage(rgba, w, h)
        tex["info"] = f"{tex['name']} | {w}x{h} | 32-bit BGRA (Changed)"
        tex["raw_chunk"] = self.build_texture_native(tex)

        self.refresh_list(idx)


    def build_texture_native(self, tex):
        # Build up new chunk of RW_TEXTURE_NATIVE (0x15) without compression (32-bit BGRA, 1 mip-map)
        name_bytes = tex["name"].encode("latin-1", errors="ignore")[:31].ljust(32, b"\x00")
        alpha_bytes = tex["alpha_name"].encode("latin-1", errors="ignore")[:31].ljust(32, b"\x00")

        # rasterFormat = 0x0500 (FORMAT_8888), fourCC = 0x15 (D3DFMT_A8R8G8B8), d3d_flags = 1 (hasAlpha)
        header_88 = struct.pack(
            "<II32s32sIIHHBBBB",
            9,                    # platformId (GTA:SA PC)
            tex["filter_flags"],  # filterFlags
            name_bytes,
            alpha_bytes,
            0x0500,               # rasterFormat (8888)
            21,                   # D3DFMT_A8R8G8B8 (0x15)
            tex["w"],
            tex["h"],
            32,                   # depth
            1,                    # mipmap count
            4,                    # rasterType (Texture)
            1,                    # flags (alpha)
        )

        struct_payload = header_88 + struct.pack("<I", len(tex["raw"])) + tex["raw"]
        struct_chunk = struct.pack("<III", RW_STRUCT, len(struct_payload), self.rw_version) + struct_payload
        ext_chunk = struct.pack("<III", RW_EXTENSION, 0, self.rw_version)

        native_payload = struct_chunk + ext_chunk
        return struct.pack("<III", RW_TEXTURE_NATIVE, len(native_payload), self.rw_version) + native_payload

    def save_txd(self):
        if not self.textures:
            return
        path = filedialog.asksaveasfilename(defaultextension=".txd", filetypes=[("RenderWare TXD", "*.txd")])
        if not path:
            return

        # 1. Struct of dictionary (number of textures + deviceId)
        dict_struct_payload = struct.pack("<HH", len(self.textures), 0)
        dict_struct = struct.pack("<III", RW_STRUCT, 4, self.rw_version) + dict_struct_payload

        # 2. All textures
        natives_data = b"".join(t["raw_chunk"] for t in self.textures)

        # 3. Final Extension of dictionary
        dict_ext = struct.pack("<III", RW_EXTENSION, 0, self.rw_version)

        dict_payload = dict_struct + natives_data + dict_ext
        full_txd = struct.pack("<III", RW_TEXTURE_DICT, len(dict_payload), self.rw_version) + dict_payload

        with open(path, "wb") as f:
            f.write(full_txd)
        messagebox.showinfo("Success!", f"Archive successfully saved:\n{path}")


if __name__ == "__main__":
    root = tk.Tk()
    app = SimpleTXDEditor(root)
    root.lift()
    root.attributes("-topmost", True)
    root.after_idle(root.attributes, "-topmost", False)
    root.mainloop()

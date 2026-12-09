"""OE material editor. Run with python material_editor.py [file.mtr]."""
import os
from pathlib import Path
import re
import sys
import tempfile
import tkinter as tk
from tkinter import filedialog, messagebox, simpledialog, ttk


CHANNELS = {
    "Diffuse": "diffusemap", "Normal": "bumpmap", "Height": "heightmap",
    "AO": "occlusionmap", "Roughness": "roughnessmap",
    "Metallic": "metallicmap", "Specular": "specularmap",
}
TOKEN = re.compile(r'//[^\n]*|/\*[\s\S]*?\*/|"(?:\\.|[^"\\])*"|[{}]|[^\s{}"/]+(?:/[^\s{}"/]+)*|/', re.M)


def definitions(source):
    depth = 0
    previous = None
    for token in TOKEN.finditer(source):
        value = token.group()
        if value.startswith(("//", "/*")):
            continue
        if value == "{":
            if depth == 0:
                if previous is None:
                    raise ValueError("Missing material name")
                name, start = previous, token.end()
            depth += 1
        elif value == "}":
            depth -= 1
            if depth < 0:
                raise ValueError("Unexpected closing brace")
            if depth == 0:
                yield name, start, token.start()
        previous = value
    if depth:
        raise ValueError("Unclosed material or stage")


def run():
    window = tk.Tk()
    window.title("OE · Material Editor")
    path = None
    source = ""
    selected = None
    toolbar = ttk.Frame(window)
    toolbar.pack(fill="x")
    materials = ttk.Combobox(toolbar, state="readonly", width=45)
    materials.pack(side="left")
    body = tk.Text(window, undo=True, width=88, height=28)
    body.pack(fill="both", expand=True)

    def commit():
        nonlocal source, selected
        if selected is not None:
            name, start, end = selected
            chunk = body.get("1.0", "end-1c")
            updated = source[:start] + chunk + source[end:]
            old_names = [d[0] for d in definitions(source)]
            if [d[0] for d in definitions(updated)] != old_names:
                raise ValueError("Edit only the selected material body")
            source = updated
            selected = name, start, start + len(chunk)

    def show(index):
        nonlocal selected
        entries = list(definitions(source))
        materials.configure(values=[entry[0] for entry in entries])
        selected = entries[index] if entries else None
        body.delete("1.0", "end")
        if selected:
            materials.current(index)
            body.insert("1.0", source[selected[1]:selected[2]])

    def switch(event):
        index = materials.current()
        commit()
        show(index)

    def load(filename):
        nonlocal path, source
        if filename:
            candidate = Path(filename)
            content = candidate.read_bytes().decode("utf-8")
            list(definitions(content))
            path, source = candidate, content
            show(0)

    def save():
        nonlocal path
        commit()
        filename = filedialog.asksaveasfilename(initialfile=path.name if path else "material.mtr",
            initialdir=path.parent if path else None, defaultextension=".mtr")
        if filename:
            target = Path(filename)
            with tempfile.NamedTemporaryFile(dir=target.parent, delete=False) as temp:
                temp.write(source.encode("utf-8"))
            try:
                os.replace(temp.name, target)
            finally:
                Path(temp.name).unlink(missing_ok=True)
            path = target

    def assign(keyword):
        texture = simpledialog.askstring("Texture", "Game texture path")
        if texture and re.fullmatch(r"[\w./-]+", texture):
            content = body.get("1.0", "end-1c")
            matches = list(re.finditer(r"(?im)^([ \t]*" + keyword + r"[ \t]+)([^\s{}]+)(?=[ \t]*(?://[^\n]*)?\r?$)", content))
            if len(matches) > 1:
                raise ValueError("Multiple stages use this channel. Edit the desired stage in the text.")
            if matches:
                a, b = matches[0].span(2)
                body.replace(f"1.0+{a}c", f"1.0+{b}c", texture)
            else:
                body.insert("1.0", f"\n    {keyword} {texture}\n")

    window.report_callback_exception = lambda kind, error, trace: messagebox.showerror("Material Editor", str(error))
    materials.bind("<<ComboboxSelected>>", switch)
    ttk.Button(toolbar, text="Open MTR", command=lambda: load(filedialog.askopenfilename(filetypes=[("Materials", "*.mtr")]))).pack(side="left")
    ttk.Button(toolbar, text="Save As", command=save).pack(side="left")
    slots = ttk.Frame(window)
    slots.pack(fill="x")
    for label, keyword in CHANNELS.items():
        ttk.Button(slots, text=label, command=lambda k=keyword: assign(k)).pack(side="left")
    source = "textures/oe/material\n{\n}\n"
    show(0)
    if len(sys.argv) > 1:
        load(sys.argv[1])
    window.mainloop()


if __name__ == "__main__":
    run()

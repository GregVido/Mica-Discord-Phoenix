"""Settings panel for the Mica Discord Phoenix preview."""

import json
from pathlib import Path
from queue import Empty, Queue
import re
from threading import Event, Thread
import tkinter as tk
from tkinter import colorchooser, filedialog, ttk

from launch_phoenix_mica import AREAS, PROJECT, atomic_json, defaults, run_preview


BACKDROP_LABELS = {"acrylic": "Acrylic", "mica": "Mica", "mica-alt": "Mica Alt", "solid": "Solid"}
HDR_LABELS = {
    "Automatic • Solid on HDR": "auto",
    "Always use solid rendering": "solid",
    "Allow translucent HDR (experimental)": "experimental",
}
PALETTE_PRESETS = {
    "Graphite": (("#14171D", 32), ("#1C2028", 55), ("#171B22", 52), ("#20242B", 56), ("#22262F", 58), ("#20252F", 64), ("#2B313D", 82), ("#29313A", 76), ("#343B48", 88)),
    "Ember": (("#1B1319", 34), ("#3B2326", 61), ("#352026", 57), ("#302024", 59), ("#321D24", 58), ("#35232A", 64), ("#4A2B31", 85), ("#43262D", 79), ("#513338", 88)),
    "Glacier": (("#111C2A", 28), ("#20364C", 55), ("#162B40", 50), ("#1B3046", 54), ("#162941", 50), ("#223A52", 61), ("#233B56", 80), ("#22354D", 75), ("#2C4664", 85)),
    "High contrast": (("#101117", 60), ("#161921", 79), ("#13161E", 79), ("#171922", 83), ("#181A22", 86), ("#181B25", 88), ("#222631", 94), ("#212530", 93), ("#272D3A", 96)),
}
BG = "#18121B"
PANEL = "#231A26"
INK = "#F7EEF4"
MUTED = "#C4AFBF"
ACCENT = "#FFA963"


def export_source(settings, destination):
    source = (PROJECT / "mods" / "mica-discord-phoenix.wh.cpp").read_text(encoding="utf-8")
    values = {"backdrop": settings["backdrop"], "hdrPolicy": settings["hdr"]}
    for area, choice in settings["areas"].items():
        values[f"{area}Color"] = json.dumps(choice["color"])
        values[f"{area}Alpha"] = str(choice["opacity"])
    for name, value in values.items():
        source, count = re.subn(rf"(?m)^- {re.escape(name)}: .*?$",
                                lambda _: f"- {name}: {value}", source)
        if count != 1:
            raise RuntimeError(f"Windhawk setting {name} has no unique default.")
    destination.write_text(source, encoding="utf-8")


class SettingsPanel:
    def __init__(self, args, settings):
        self.args = args
        self.root = tk.Tk()
        self.root.title("Mica Discord Phoenix")
        self.root.configure(background=BG)
        self.root.minsize(630, 695)
        self.root.geometry("680x745")
        self.root.protocol("WM_DELETE_WINDOW", self.close)
        self.material = tk.StringVar()
        self.hdr = tk.StringVar()
        self.preset = tk.StringVar(value="Select a preset")
        self.status = tk.StringVar(value="Choose a backdrop or start a Phoenix preview.")
        self.opacities = {}
        self.colors = {}
        self.swatches = {}
        self.events = Queue()
        self.changes = Queue()
        self.stop = Event()
        self.worker = None
        self.closing = False
        self.logo_frame = 0
        self.logo_timer = None
        self.build()
        self.set_config(settings)
        self.root.after(120, self.read_events)

    def build(self):
        style = ttk.Style(self.root)
        style.theme_use("clam")
        style.configure(".", background=BG, foreground=INK, font=("Segoe UI", 10))
        style.configure("TFrame", background=BG)
        style.configure("TLabel", background=BG, foreground=INK)
        style.configure("Muted.TLabel", foreground=MUTED)
        style.configure("Heading.TLabel", font=("Segoe UI Semibold", 23))
        style.configure("TButton", background=PANEL, bordercolor="#563B4F", padding=(10, 5))
        style.map("TButton", background=[("active", "#392838")])
        style.configure("Accent.TButton", background=ACCENT, foreground="#28141A")
        style.map("Accent.TButton", background=[("active", "#FFC291")])
        style.configure("TRadiobutton", background=BG, indicatorbackground=PANEL)
        style.map("TRadiobutton", indicatorbackground=[("selected", ACCENT)],
                  background=[("active", BG)])
        style.configure("TCombobox", fieldbackground=PANEL, foreground=INK, arrowcolor=INK)
        style.map("TCombobox", fieldbackground=[("readonly", PANEL)],
                  foreground=[("readonly", INK)], selectbackground=[("readonly", PANEL)])
        style.configure("Horizontal.TScale", background=ACCENT, troughcolor="#423243")
        style.configure("TSpinbox", fieldbackground=PANEL, foreground=INK, arrowsize=11)

        content = ttk.Frame(self.root, padding=(22, 16))
        content.pack(fill="both", expand=True)
        header = ttk.Frame(content)
        header.pack(fill="x", pady=(1, 16))
        try:
            self.icon = tk.PhotoImage(file=PROJECT / "assets" / "logo.png")
            self.root.iconphoto(True, self.icon)
            self.logo = self.icon.subsample(4, 4)
            self.logo_label = ttk.Label(header, image=self.logo)
            self.logo_label.pack(side="left", padx=(0, 12))
            self.logo_timer = self.root.after(95, self.animate)
        except tk.TclError:
            self.logo = None
        title = ttk.Frame(header)
        title.pack(side="left")
        ttk.Label(title, text="Mica Discord Phoenix", style="Heading.TLabel").pack(anchor="w")
        ttk.Label(title, text="Windows backdrop and surface palette",
                  style="Muted.TLabel").pack(anchor="w")

        ttk.Label(content, text="Backdrop", font=("Segoe UI Semibold", 11)).pack(anchor="w")
        materials = ttk.Frame(content)
        materials.pack(fill="x", pady=(6, 9))
        for value, label in BACKDROP_LABELS.items():
            ttk.Radiobutton(materials, text=label, variable=self.material, value=value).pack(
                side="left", padx=(0, 18))
        hdr = ttk.Frame(content)
        hdr.pack(fill="x", pady=(0, 8))
        ttk.Label(hdr, text="HDR text protection").pack(side="left", padx=(0, 10))
        ttk.Combobox(hdr, values=tuple(HDR_LABELS), textvariable=self.hdr,
                     state="readonly", width=39).pack(side="left")

        presets = ttk.Frame(content)
        presets.pack(fill="x", pady=(0, 13))
        ttk.Label(presets, text="Palette preset").pack(side="left", padx=(0, 10))
        preset_list = ttk.Combobox(presets, values=tuple(PALETTE_PRESETS),
                                   textvariable=self.preset, state="readonly", width=23)
        preset_list.pack(side="left")
        preset_list.bind("<<ComboboxSelected>>", self.load_preset)

        surfaces = ttk.Frame(content)
        surfaces.pack(fill="x")
        surfaces.columnconfigure(2, weight=1)
        for column, heading in enumerate(("Surface", "Color", "Opacity")):
            ttk.Label(surfaces, text=heading, style="Muted.TLabel").grid(
                row=0, column=column, sticky="w", padx=(0, 10), pady=(0, 3))
        for row, (area, (label, _, _)) in enumerate(AREAS.items(), 1):
            ttk.Label(surfaces, text=label, width=25).grid(row=row, column=0, sticky="w")
            self.colors[area] = tk.StringVar()
            color = tk.Button(surfaces, width=10, relief="flat", borderwidth=0,
                              textvariable=self.colors[area], cursor="hand2",
                              font=("Consolas", 9),
                              command=lambda key=area: self.pick_color(key))
            color.grid(row=row, column=1, padx=(0, 16), pady=3, sticky="w")
            self.swatches[area] = color
            opacity = tk.DoubleVar()
            self.opacities[area] = opacity
            slider = ttk.Scale(surfaces, from_=0, to=100, variable=opacity)
            slider.grid(row=row, column=2, sticky="ew", padx=(0, 10))
            display = tk.StringVar(value="0%")
            ttk.Label(surfaces, textvariable=display, width=6, anchor="e").grid(
                row=row, column=3, sticky="e")
            opacity.trace_add("write", lambda *_args, value=opacity, text=display:
                              text.set(f"{round(value.get())}%"))
            slider.bind("<Left>", lambda _event, value=opacity: self.nudge(value, -1))
            slider.bind("<Right>", lambda _event, value=opacity: self.nudge(value, 1))

        footer = ttk.Frame(content)
        footer.pack(fill="x", pady=(18, 8))
        self.preview_button = ttk.Button(footer, text="Start preview",
                                         style="Accent.TButton", command=self.preview)
        self.preview_button.pack(side="left", padx=(0, 8))
        self.apply_button = ttk.Button(footer, text="Apply", command=self.apply)
        self.apply_button.pack(side="left", padx=(0, 8))
        self.apply_button.state(["disabled"])
        ttk.Button(footer, text="Save profile", command=self.save).pack(side="left", padx=(0, 8))
        ttk.Button(footer, text="Export Windhawk mod", command=self.export).pack(side="left")
        ttk.Button(footer, text="Reset", command=lambda: self.set_config(defaults())).pack(side="right")
        ttk.Label(content, textvariable=self.status, style="Muted.TLabel",
                  wraplength=604).pack(fill="x")

    def animate(self):
        try:
            frame = tk.PhotoImage(file=PROJECT / "assets" / "logo-animated.gif",
                                  format=f"gif -index {self.logo_frame}").subsample(3, 3)
            self.logo_label.configure(image=frame)
            self.logo = frame
            self.logo_frame = (self.logo_frame + 1) % 24
            self.logo_timer = self.root.after(95, self.animate)
        except tk.TclError:
            self.logo_timer = None

    def nudge(self, value, delta):
        value.set(max(0, min(100, round(value.get()) + delta)))
        return "break"

    def pick_color(self, key):
        _, selected = colorchooser.askcolor(self.colors[key].get(), parent=self.root,
                                             title=AREAS[key][0])
        if selected:
            self.set_color(key, selected.upper())

    def set_color(self, key, color):
        self.colors[key].set(color)
        red, green, blue = bytes.fromhex(color[1:])
        text = "#171018" if red * .2126 + green * .7152 + blue * .0722 > 145 else "#FFFFFF"
        self.swatches[key].configure(background=color, activebackground=color,
                                     foreground=text, activeforeground=text)

    def config(self):
        return {"backdrop": self.material.get(), "hdr": HDR_LABELS[self.hdr.get()],
                "areas": {area: {"color": self.colors[area].get(),
                                 "opacity": round(self.opacities[area].get())}
                          for area in AREAS}}

    def set_config(self, settings):
        self.material.set(settings["backdrop"])
        self.hdr.set(next(label for label, key in HDR_LABELS.items() if key == settings["hdr"]))
        self.preset.set("Select a preset")
        for area, choice in settings["areas"].items():
            self.set_color(area, choice["color"])
            self.opacities[area].set(choice["opacity"])

    def load_preset(self, _event=None):
        preset = PALETTE_PRESETS[self.preset.get()]
        for area, (color, opacity) in zip(AREAS, preset, strict=True):
            self.set_color(area, color)
            self.opacities[area].set(opacity)
        self.preset.set("Select a preset")

    def save(self):
        try:
            atomic_json(self.args.profile, self.config())
            self.status.set(f"Saved {self.args.profile.name}.")
        except OSError as error:
            self.status.set(str(error))

    def export(self):
        selected = filedialog.asksaveasfilename(
            parent=self.root, defaultextension=".cpp", initialfile="mica-discord-phoenix.wh.cpp",
            filetypes=[("Windhawk mod", "*.wh.cpp")])
        if selected:
            try:
                export_source(self.config(), Path(selected))
                self.status.set(f"Saved {Path(selected).name} with your palette as defaults.")
            except (OSError, RuntimeError) as error:
                self.status.set(str(error))

    def preview(self):
        if self.worker and self.worker.is_alive():
            self.stop.set()
            self.preview_button.state(["disabled"])
            self.apply_button.state(["disabled"])
            self.status.set("Stopping preview…")
            return
        self.stop.clear()
        self.changes = Queue()
        settings = self.config()
        self.preview_button.configure(text="Stop preview")
        self.status.set("Starting Phoenix…")
        self.worker = Thread(target=self.run, args=(settings,))
        self.worker.start()

    def run(self, settings):
        try:
            run_preview(self.args, settings, self.stop,
                        lambda message: self.events.put(("status", message)), self.changes)
            self.events.put(("done", "Preview closed."))
        except (OSError, RuntimeError, ValueError) as error:
            self.events.put(("done", str(error)))

    def apply(self):
        self.changes.put(self.config())
        self.status.set("Applying changes…")

    def read_events(self):
        try:
            while True:
                event, message = self.events.get_nowait()
                self.status.set(message)
                if event == "done":
                    self.apply_button.state(["disabled"])
                    self.preview_button.state(["!disabled"])
                    self.preview_button.configure(text="Start preview")
                elif " active " in message.lower():
                    self.apply_button.state(["!disabled"])
        except Empty:
            pass
        if self.closing and (self.worker is None or not self.worker.is_alive()):
            if self.logo_timer is not None:
                self.root.after_cancel(self.logo_timer)
            self.root.destroy()
        else:
            self.root.after(120, self.read_events)

    def close(self):
        self.closing = True
        self.stop.set()


def open_settings(args, settings):
    SettingsPanel(args, settings).root.mainloop()

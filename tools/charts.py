"""Generate the before/after performance charts for the VitaWorks repositories.

  python tools/charts.py

Writes <name>-light.svg and <name>-dark.svg for every chart into each repository's docs/ folder.
READMEs show them with <picture> + prefers-color-scheme, so GitHub picks the variant that
matches the viewer's theme. All numbers come from device/results/device_results.csv and the
measurements quoted in the READMEs (PS Vita 3.74, SanDisk 1 TB microSD in an SD2Vita, exFAT,
64 KiB clusters). Charts are horizontal bars: a gray baseline ("before") and a blue result.
"""
import os
from html import escape

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))

THEMES = {
    # GitHub's own canvas and text colours, so the image sits flush on the page
    "light": dict(bg="#ffffff", text="#1f2328", muted="#59636e", grid="#d1d9e0",
                  base="#8c959f", new="#257de0", hatch="#8c959f"),
    "dark": dict(bg="#0d1117", text="#e6edf3", muted="#9198a1", grid="#30363d",
                 base="#6e7681", new="#338ced", hatch="#6e7681"),
}
FONT = "-apple-system, BlinkMacSystemFont, 'Segoe UI', 'Noto Sans', Helvetica, Arial, sans-serif"


def bar_chart(path_base, title, subtitle, groups, unit, series_names, footnote, xmax=None, ticks=None):
    """groups: [(label, [(value, value_label, unfinished), ...one per series])]"""
    W = 860
    left = 210            # room for group labels
    right = 150           # room for value labels past the bar end
    top = 92 if len(series_names) > 1 else 74
    bar_h, gap_in, gap_group = 22, 4, 22
    n_series = len(series_names)
    group_h = n_series * bar_h + (n_series - 1) * gap_in
    plot_h = len(groups) * group_h + (len(groups) - 1) * gap_group
    H = top + plot_h + 34 + (18 * len(footnote)) + 16
    vmax = xmax or max(v for _, vals in groups for v, _, _ in vals)
    pw = W - left - right
    sx = lambda v: left + pw * v / vmax

    for theme, c in THEMES.items():
        o = []
        o.append(f'<svg xmlns="http://www.w3.org/2000/svg" width="{W}" height="{H}" viewBox="0 0 {W} {H}" '
                 f'role="img" aria-label="{escape(title)}" font-family="{FONT}">')
        o.append(f'<title>{escape(title)}</title>')
        o.append('<defs><pattern id="hatch" width="6" height="6" patternUnits="userSpaceOnUse" '
                 f'patternTransform="rotate(45)"><rect width="6" height="6" fill="{c["bg"]}"/>'
                 f'<line x1="0" y1="0" x2="0" y2="6" stroke="{c["hatch"]}" stroke-width="2.5"/></pattern></defs>')
        o.append(f'<rect width="{W}" height="{H}" rx="8" fill="{c["bg"]}"/>')
        o.append(f'<text x="24" y="34" font-size="18" font-weight="600" fill="{c["text"]}">{escape(title)}</text>')
        o.append(f'<text x="24" y="56" font-size="13" fill="{c["muted"]}">{escape(subtitle)}</text>')
        # legend
        lx = 24
        for i, name in enumerate(series_names if n_series > 1 else []):  # one series: the title names it
            col = c["base"] if i == 0 else c["new"]
            o.append(f'<rect x="{lx}" y="68" width="12" height="12" rx="3" fill="{col}"/>')
            o.append(f'<text x="{lx + 18}" y="78.5" font-size="12.5" fill="{c["text"]}">{escape(name)}</text>')
            lx += 18 + 7.4 * len(name) + 26
        # grid + ticks
        axis_y = top + plot_h + 8
        for t in (ticks or []):
            x = sx(t)
            o.append(f'<line x1="{x:.1f}" y1="{top - 6}" x2="{x:.1f}" y2="{axis_y}" stroke="{c["grid"]}" stroke-width="1"/>')
            o.append(f'<text x="{x:.1f}" y="{axis_y + 16}" font-size="11.5" text-anchor="middle" fill="{c["muted"]}">{t:g}{unit}</text>')
        o.append(f'<line x1="{left}" y1="{top - 6}" x2="{left}" y2="{axis_y}" stroke="{c["muted"]}" stroke-width="1"/>')
        # bars
        y = top
        for label, vals in groups:
            lines = label.split("\n")
            cy = y + group_h / 2 - (len(lines) - 1) * 8
            for k, ln in enumerate(lines):
                o.append(f'<text x="{left - 12}" y="{cy + 4.5 + k * 16:.1f}" font-size="{13 if k == 0 else 11.5}" '
                         f'text-anchor="end" fill="{c["text"] if k == 0 else c["muted"]}"'
                         f'{" font-weight=\"600\"" if k == 0 else ""}>{escape(ln)}</text>')
            for i, (v, vl, unfinished) in enumerate(vals):
                # one series: results are blue, an unfinished baseline stays hatched gray
                col = c["base"] if (unfinished or (i == 0 and n_series > 1)) else c["new"]
                w = max(sx(v) - left, 3)
                fill = "url(#hatch)" if unfinished else col
                # rounded data end, square at the baseline
                o.append(f'<path d="M{left},{y} h{w - 4:.1f} a4,4 0 0 1 4,4 v{bar_h - 8} a4,4 0 0 1 -4,4 h{-(w - 4):.1f} z" '
                         f'fill="{fill}"{f" stroke=\"{col}\" stroke-width=\"1.5\"" if unfinished else ""}/>')
                o.append(f'<text x="{left + w + 8:.1f}" y="{y + bar_h / 2 + 4.5}" font-size="12.5" '
                         f'fill="{c["text"]}">{escape(vl)}</text>')
                y += bar_h + gap_in
            y += gap_group - gap_in
        fy = axis_y + 40
        for fn in footnote:
            o.append(f'<text x="24" y="{fy}" font-size="11.5" fill="{c["muted"]}">{escape(fn)}</text>')
            fy += 18
        o.append('</svg>')
        os.makedirs(os.path.dirname(path_base), exist_ok=True)
        with open(f"{path_base}-{theme}.svg", "w", encoding="utf-8", newline="\n") as f:
            f.write("\n".join(o) + "\n")


BOARD = "PS Vita 3.74 · SanDisk 1 TB microSD in SD2Vita · exFAT, 64 KiB clusters · installs started over FTP"


def main():
    vs = os.path.join(ROOT, "VitaShell", "docs")
    mk = os.path.join(ROOT, "vwmkdir", "docs")
    vw = os.path.join(ROOT, "docs")

    # ---- VitaWorks: the whole project, stock vs today ----
    bar_chart(os.path.join(vw, "install-time-overall"),
              "VPK install time: stock VitaShell 2.02 vs VitaWorks",
              "Seconds from install request to installed app (lower is better)",
              [("mixed", [(565.8, "565.8 s", False), (33.5, "33.5 s  (17× faster)", False)]),
               ("many_small", [(671, "> 671 s, did not finish", True), (40.1, "40.1 s  (> 16× faster)", False)]),
               ("big_files", [(31.6, "31.6 s", False), (21.8, "21.8 s  (31% less)", False)])],
              " s", ["Stock VitaShell 2.02", "VitaWorks (VitaShell fork + vwmkdir + IOStaging 512 KiB)"],
              [BOARD,
               "mixed 605 files / 41 MB · many_small 2,503 files, 361 folders / 20 MB · big_files 9 files / 61 MB.",
               "VitaWorks: mean of 2–3 runs; stock: single runs (the many_small run was cut off at 671 s)."],
              xmax=700, ticks=[0, 100, 200, 300, 400, 500, 600, 700])

    bar_chart(os.path.join(vw, "many-small-steps"),
              "many_small install time, step by step",
              "2,503 files in 361 folders · each bar adds one change (lower is better)",
              [("Stock VitaShell 2.02", [(671, "> 671 s, did not finish", True)]),
               ("One-pass extract\nVitaShell fork", [(104.9, "104.9 s", False)]),
               ("+ writer thread\nVitaShell fork", [(107.8, "107.8 s  (no gain here: create-bound)", False)]),
               ("+ fast exFAT mkdir\nvwmkdir", [(41.7, "41.7 s", False)]),
               ("+ 50 ms promote poll\nVitaShell fork", [(40.1, "40.1 s", False)])],
              " s", ["Install time"],
              [BOARD,
               "Means of 2–3 runs where available; the same install varies by up to 8–10 s from run to run on this card."],
              xmax=700, ticks=[0, 100, 200, 300, 400, 500, 600, 700])

    bar_chart(os.path.join(vw, "sd2vita-staging"),
              "SD2Vita throughput by IOStaging buffer size",
              "Sequential MiB/s measured by VW Bench (higher is better)",
              [("Read", [(19.5, "19.5 MiB/s", False), (20.0, "20.0 MiB/s  (+3%)", False)]),
               ("Write", [(15.3, "15.3 MiB/s", False), (16.8, "16.8 MiB/s  (+10%)", False)])],
              "", ["128 KiB (IOStaging default)", "512 KiB (VitaWorks setting)"],
              [BOARD.replace(" · installs started over FTP", ""),
               "1 MiB gave the same result as 512 KiB; IOStaging must never exceed 1 MiB (ADMA table limit)."],
              xmax=25, ticks=[0, 5, 10, 15, 20, 25])

    # ---- VitaShell fork: its own changes only (no kernel patch) ----
    bar_chart(os.path.join(vs, "install-time"),
              "VPK install time: VitaShell 2.02 vs this fork",
              "Seconds from install request to installed app, VitaShell changes only (lower is better)",
              [("mixed", [(565.8, "565.8 s", False), (33.7, "33.7 s  (17× faster)", False)]),
               ("many_small", [(671, "> 671 s, did not finish", True), (107.8, "107.8 s  (> 6× faster)", False)])],
              " s", ["VitaShell 2.02", "This fork (one-pass extract + writer thread)"],
              [BOARD,
               "Same card and test packages, no kernel patches loaded, single runs. big_files (9 large files) is card-bound:",
               "its extract phase is about 21% faster, within run-to-run noise of the whole install.",
               "many_small is bound by exFAT folder creation; the vwmkdir kernel plugin takes it to ~40 s."],
              xmax=700, ticks=[0, 100, 200, 300, 400, 500, 600, 700])

    bar_chart(os.path.join(vs, "promote-poll"),
              "Promote step: 1 s polling vs 50 ms polling",
              "Seconds for the promote step of the same install (lower is better)",
              [("Replacing a 6-file app", [(3.05, "3.05 s", False), (2.21, "2.21 s  (−0.84 s)", False)]),
               ("Replacing a 605-file app", [(5.05, "5.05 s", False), (4.53, "4.53 s  (−0.52 s)", False)]),
               ("Replacing a 2,503-file app", [(13.05, "13.05 s", False), (12.85, "12.8–12.9 s  (−0.2 s)", False)])],
              " s", ["Sony's 1 s poll", "50 ms poll (this fork)"],
              ["Most of the promote time is the system deleting the app being replaced (about 4 ms per file).",
               "Before: always a whole number of seconds; after: finishes within 50 ms of the real work."],
              xmax=14, ticks=[0, 2, 4, 6, 8, 10, 12, 14])

    bar_chart(os.path.join(vs, "pre-extract-reads"),
              "Data read before extraction starts (file-browser install)",
              "MB read to list the archive and run the extended-permissions check (lower is better)",
              [("many_small", [(38.4, "38.4 MB", False), (19.2, "19.2 MB  (−50%)", False)]),
               ("mixed", [(43.4, "43.4 MB", False), (21.7, "21.7 MB  (−50%)", False)]),
               ("VitaShell VPK", [(2.2, "2.2 MB", False), (1.8, "1.8 MB", False)])],
              " MB", ["Two passes (2.02)", "One pass (this fork)"],
              ["Measured on the PC test harness with the real archive.c; the card reads about 20 MB/s,",
               "so the saving is roughly 1 s per install of this size."],
              xmax=50, ticks=[0, 10, 20, 30, 40, 50])

    # ---- vwmkdir ----
    bar_chart(os.path.join(mk, "mkdir-time"),
              "Time to create one folder on exFAT (64 KiB clusters)",
              "Milliseconds per mkdir (lower is better)",
              [("Kernel trace\n10 test folders", [(158, "158 ms", False), (13.0, "13.0 ms  (12× faster)", False)]),
               ("FTP MKD\nmedian, incl. ~3.6 ms network", [(158, "~158 ms", False), (15.5, "15.5 ms", False)])],
              " ms", ["Stock SceExfatfs", "With vwmkdir"],
              ["Stock: 128 separate one-sector writes to zero the new cluster; vwmkdir: one 1-sector + one 127-sector write.",
               "PS Vita 3.74 · SanDisk 1 TB microSD in SD2Vita · exFAT, 64 KiB clusters."],
              xmax=180, ticks=[0, 30, 60, 90, 120, 150, 180])

    bar_chart(os.path.join(mk, "install-time"),
              "Effect on a VPK install with many folders",
              "many_small: 2,503 files in 361 folders, installed with the VitaWorks VitaShell (lower is better)",
              [("many_small", [(101.6, "101.6 s", False), (41.7, "41.7 s  (−59%)", False)]),
               ("mixed\n13 folders", [(32.7, "32.7 s", False), (32.0, "32.0 s  (within noise)", False)])],
              " s", ["Without vwmkdir", "With vwmkdir"],
              ["Means of 2–3 runs; the same install varies by up to 8–10 s from run to run on this card.",
               "Installs verified byte-for-byte with the patch active."],
              xmax=120, ticks=[0, 20, 40, 60, 80, 100, 120])
    print("charts written")


if __name__ == "__main__":
    main()

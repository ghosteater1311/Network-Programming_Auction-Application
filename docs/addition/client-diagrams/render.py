"""Build diagrams.pdf from the SVG drawings with LaTeX's default fonts."""
import os
from pathlib import Path
import subprocess
from tempfile import TemporaryDirectory
import xml.etree.ElementTree as ET

os.environ.setdefault("QT_QPA_PLATFORM", "offscreen")
from PySide6.QtCore import QByteArray, QMarginsF, QRectF, QSizeF
from PySide6.QtGui import QFont, QFontMetricsF, QGuiApplication, QPageLayout, QPageSize, QPainter, QPdfWriter
from PySide6.QtSvg import QSvgRenderer


def label(node):
    """Keep the SVG baseline and limit the new text to its original space."""
    a = node.attrib
    x, y, size = float(a["x"]), float(a["y"]), int(a["font-size"])
    anchor = {"start": "l", "middle": "c", "end": "r"}[a["text-anchor"]]
    bold = a["font-weight"] == "bold"
    font = QFont(a["font-family"])
    font.setBold(bold)
    font.setPixelSize(size)
    width = QFontMetricsF(font).horizontalAdvance(node.text)
    if a["font-family"] == "Menlo":
        style = r"\ttfamily"
    else:
        style = r"\bfseries" if bold else ""
    special = {"_": r"\_", "«": "(", "»": ")", "→": r"$\rightarrow$",
               "&": r"\&", "#": r"\#", "%": r"\%"}
    text = "".join(special.get(c, c) for c in node.text)
    return (rf"\put({x},{810-y}){{\makebox[0pt][{anchor}]{{"
            rf"\color[HTML]{{{a['fill'][1:]}}}\fitlabel{{{size/20}}}{{{width/2:.2f}bp}}"
            rf"{{{style} {text}}}" + "}}")


def draw_shapes(files, path):
    """Render the lines and boxes with Qt, keeping labels for LaTeX."""
    pdf = QPdfWriter(str(path))
    pdf.setResolution(144)
    pdf.setPageSize(QPageSize(QSizeF(720, 405), QPageSize.Point))
    pdf.setPageMargins(QMarginsF(), QPageLayout.Point)
    painter = QPainter(pdf)
    pages = []
    try:
        for page, path in enumerate(files):
            root = ET.parse(path).getroot()
            labels = []
            for node in list(root):
                if node.tag.endswith("}text"):
                    labels.append(label(node))
                    root.remove(node)
            svg = QSvgRenderer(QByteArray(ET.tostring(root)))
            if not svg.isValid():
                raise ValueError(path)
            if page and not pdf.newPage():
                raise OSError("Cannot write PDF page")
            svg.render(painter, QRectF(0, 0, pdf.width(), pdf.height()))
            pages.append("\n".join(labels))
    finally:
        painter.end()
    return pages


def main():
    ET.register_namespace("", "http://www.w3.org/2000/svg")
    app = QGuiApplication([])
    here = Path(__file__).resolve().parent
    files = sorted(here.glob("[0-9][0-9]-*.svg"))
    if [int(f.name[:2]) for f in files] != list(range(1, 15)):
        raise ValueError("Keep diagram numbers 01 to 14 in the order used by client.tex")
    with TemporaryDirectory() as tmp:
        folder = Path(tmp)
        pages = draw_shapes(files, folder / "shapes.pdf")
        source = r"""\documentclass[multi=picture]{standalone}
\usepackage{graphicx,xcolor}
\setlength{\unitlength}{.5bp}
\newsavebox{\labelbox}
\newcommand{\fitlabel}[3]{%
  \sbox{\labelbox}{\scalebox{#1}{#3}}%
  \ifdim\wd\labelbox>#2\resizebox{#2}{\height}{\usebox{\labelbox}}%
  \else\usebox{\labelbox}\fi}
\begin{document}
"""
        for i, labels in enumerate(pages, 1):
            source += (r"\begin{picture}(1440,810)" + "\n" +
                       rf"\put(0,0){{\includegraphics[page={i}]{{shapes.pdf}}}}" +
                       "\n" + labels + "\n" + r"\end{picture}" + "\n")
        (folder / "diagrams.tex").write_text(source + r"\end{document}")
        subprocess.run(["pdflatex", "-interaction=nonstopmode", "-halt-on-error", "diagrams.tex"],
                       cwd=folder, check=True)
        (here / "diagrams.pdf").write_bytes((folder / "diagrams.pdf").read_bytes())
    app.quit()


if __name__ == "__main__":
    main()

"""Build and read back Harbor NX preview archives from the repository root."""

from hashlib import sha256
from pathlib import Path
from struct import unpack_from
from zipfile import ZIP_DEFLATED, ZipFile

APPS = {
    "HarborMedia": ("影音中心", "1.3.0"),
    "HarborSports": ("看球", "1.0.0"),
}
OUT = Path("dist")


def verify_nro(app, title, version):
    path = Path("SD/switch") / app / f"{app}.nro"
    data = path.read_bytes()
    mod, = unpack_from("<I", data, 4)
    aset, = unpack_from("<I", data, 24)
    magic, revision, icon, size, meta, length = unpack_from("<4sIQQQQ", data, aset)
    nacp = data[aset + meta:aset + meta + length]
    banner = Path("assets", app + ".rgba").read_bytes()
    if not all((
        data[16:20] == b"NRO0",
        data[mod:mod + 4] == b"MOD0",
        data[mod + 52:mod + 60] == b"LNY2\1\0\0\0",
        magic == b"ASET" and revision == 0,
        len(nacp) == length == 16384,
        data[aset + icon:aset + icon + size] == Path("assets", app + ".jpg").read_bytes(),
        len(banner) == 620 * 132 * 4 and banner in data[:aset],
        nacp.split(b"\0", 1)[0].decode() == "海湾 · " + title,
        nacp[0x3060:0x3070].split(b"\0", 1)[0].decode() == version,
    )):
        raise ValueError(f"Invalid NRO, artwork or metadata in {path}")
    return path


def archive(name, members):
    target = OUT / name
    temporary = target.with_suffix(".tmp")
    with ZipFile(temporary, "w", ZIP_DEFLATED, compresslevel=6) as bundle:
        for entry, path in members.items():
            if path.is_symlink() or not path.is_file():
                raise ValueError(f"Expected a regular file at {path}")
            bundle.write(path, entry)
    with ZipFile(temporary) as bundle:
        if bundle.namelist() != list(members):
            raise ValueError(f"Unexpected entries in {name}")
        for entry, path in members.items():
            if bundle.read(entry) != path.read_bytes():
                raise ValueError(f"Archive readback failed for {entry}")
    temporary.replace(target)
    return target


def main():
    OUT.mkdir(exist_ok=True)
    sources = [Path(name) for name in (
        "LICENSE", "THIRD_PARTY.txt", "Makefile", "BUILD.md", "GUIDE.md",
        "README.md", "README.en.md", "CONTRIBUTING.md", "SECURITY.md",
        ".gitignore", ".editorconfig", ".gitattributes", ".clang-format",
    )]
    for pattern in (
        "src/*.cpp", "src/*.hpp", "include/*.hpp", "assets/*.rgba", "assets/*.jpg",
        "third_party/*.h", "third_party/FFmpeg-LGPL-2.1.txt", "third_party/ffmpeg-7.1.6.tar.xz",
        "tools/preview.cpp", "tools/Icons.swift", "tools/package.py", "tools/build-media.sh",
        "docs/*.html", "docs/*.svg", "docs/*.js", "docs/*.css", "docs/.nojekyll",
        "docs/images/*.png", "docs/images/*.jpg", ".github/ISSUE_TEMPLATE/*.yml",
        ".github/PULL_REQUEST_TEMPLATE.md",
    ):
        sources.extend(sorted(Path().glob(pattern)))
    source = archive("HarborNX-source.zip", {p.as_posix(): p for p in sources})
    packages = [source]
    for app, (title, version) in APPS.items():
        nro = verify_nro(app, title, version)
        files = {
            nro.relative_to("SD").as_posix(): nro,
            "LICENSE": Path("LICENSE"),
            "THIRD_PARTY.txt": Path("THIRD_PARTY.txt"),
            "third_party/FFmpeg-LGPL-2.1.txt": Path("third_party/FFmpeg-LGPL-2.1.txt"),
            "GUIDE.md": Path("GUIDE.md"),
            "source/HarborNX-source.zip": source,
        }
        for image in ("bili", "screen4", "fixtures"):
            path = Path("docs/images", f"{image}.png")
            files[path.as_posix()] = path
        packages.append(archive(f"{app}-{version}.zip", files))
    hashes = "".join(f"{sha256(p.read_bytes()).hexdigest()}  {p.name}\n" for p in packages)
    (OUT / "SHA256SUMS.txt").write_text(hashes, encoding="ascii")
    print(hashes, end="")


if __name__ == "__main__":
    main()

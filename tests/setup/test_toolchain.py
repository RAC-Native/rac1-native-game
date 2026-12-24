"""tools/windows/toolchain.ps1 after a setup that was stopped in the middle, and with a package an update added. It runs with
PowerShell and the real pacman, on a small stand-in for MSYS2 (a folder with a local repository of tiny packages): no
Windows, no network.
Run: python3 tests/setup/test_toolchain.py (needs pwsh, pacman, repo-add and bsdtar, as root; skipped without them)"""
import hashlib
import os
import re
import shutil
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
PWSH = os.environ.get("PWSH") or shutil.which("pwsh")
SCRIPT = (ROOT / "tools/windows/toolchain.ps1").read_text(encoding="utf-8")
STAMP = re.search(r"'(\.\w+-updated)'", SCRIPT).group(1)
P = "mingw-w64-clang-x86_64-"

# MSYS2's programs: bash runs the command with pacman on the stand-in's root; pacman notes what it is asked
PACMAN = """#!/bin/bash
root="$(cd "$(dirname "$0")/../.." && pwd)"
echo "$*" >> "$root/../pacman.log"
[ -e "$root/../offline" ] && [[ "$1" == -Sy* ]] && exit 1
if [ -e "$root/../core-update" ] && [[ "$1" == -Syu ]]; then rm "$root/../core-update"; exit 0; fi
exec %s --root "$root" --dbpath "$root/var/lib/pacman" --cachedir "$root/var/cache" --config "$root/etc/test.conf" \\
    --logfile "$root/../alpm.log" "$@"
"""
BASH = """#!/bin/bash
bin="$(cd "$(dirname "$0")" && pwd)"
[ -e "$bin/broken" ] && exit 127
case "$*" in
    *keyring.sh) f="${@: -1}"  # (as MSYS2's programs read their arguments: an ' in one without spaces is a quote, and goes)
        [[ "$f" == *" "* ]] || f="${f//\\'/}"
        [ -f "$f" ] || { echo "bash: $f: No such file or directory"; exit 127; }
        mkdir -p "$bin/../../etc/pacman.d/gnupg"; touch "$bin/../../etc/pacman.d/gnupg/pubring.kbx";;
    *p11-kit*) ;;
    *"/usr/bin/pacman --version") ;;
    *) pacman() { "$bin/pacman.exe" "$@"; }; export bin; export -f pacman; exec bash -c "${@: -1}";;
esac
"""


@unittest.skipUnless(PWSH and all(map(shutil.which, ("pacman", "repo-add", "bsdtar"))) and hasattr(os, "geteuid")
                     and os.geteuid() == 0, "no PowerShell or pacman, or not root")
class Toolchain(unittest.TestCase):
    def setUp(self):
        self.dir = Path(tempfile.mkdtemp(prefix="rac-O'Neil-" if "apostrophe" in self.id() else "rac-tools-"))
        self.addCleanup(shutil.rmtree, self.dir, ignore_errors=True)
        self.tools, self.repo = self.dir / ".toolchain", self.dir / "repo"
        self.msys = self.tools / "msys64"
        self.local = self.msys / "var/lib/pacman/local"
        (self.dir / "tools/windows").mkdir(parents=True)
        self.repo.mkdir()
        self.tools.mkdir()
        shutil.copy(ROOT / "tools/windows/keyring.sh", self.dir / "tools/windows")
        self.wanted = re.search(r"\$Packages = @\((.*?)\)", SCRIPT, re.S).group(1)
        self.wanted = re.findall(r"'([^']+)'", self.wanted)
        self.package("libs", "clang64/lib/libs.a")  # (a library: nobody asks for it by name)
        self.package("clang", "clang64/bin/clang.exe", "clang64/bin/clang++.exe", depends="libs")
        for name in self.wanted + ["crt", "headers", "winpthreads", "libc++", "libunwind", "compiler-rt"]:
            if name != "clang":
                self.package(name, f"clang64/share/{name}")
        # MSYS2's archive: a program that unpacks it
        base = self.dir / "base/msys64"
        for d in ("usr/bin", "etc", "var/lib/pacman/local", "var/cache"):
            (base / d).mkdir(parents=True)
        for name, text in (("bash.exe", BASH), ("pacman.exe", PACMAN % shutil.which("pacman"))):
            (base / "usr/bin" / name).write_text(text)
            (base / "usr/bin" / name).chmod(0o755)
        (base / "etc/pacman.conf").write_text("[clang64]\n")
        (base / "etc/test.conf").write_text("[options]\nArchitecture = auto\nSigLevel = Never\n"
                                            f"[clang64]\nServer = file://{self.repo}\n")
        for cert in ("clang64/etc/ssl/cert.pem", "clang64/etc/ssl/certs/ca-bundle.crt",
                     "clang64/etc/pki/ca-trust/extracted/pem/tls-ca-bundle.pem"):
            (base / cert).parent.mkdir(parents=True, exist_ok=True)
            (base / cert).write_text("x" * 2000)
        sfx = f'#!/bin/bash\ncp -a "{base}" "{self.tools}/"\necho unpacked >> "{self.dir}/unpacked"\n'
        self.sfx = self.tools / re.sub(r"\$MsysRelease", re.search(r"\$MsysRelease = '(\d+)'", SCRIPT).group(1),
                                       "msys2-base-$MsysRelease.sfx.exe")
        self.put_sfx = lambda: (self.sfx.write_text(sfx), self.sfx.chmod(0o755))
        self.put_sfx()
        self.script(SCRIPT, hashlib.sha256(sfx.encode()).hexdigest())
        dxc = re.search(r"\$DxcRelease = '([^']+)'", SCRIPT)
        if dxc:
            (self.tools / "dxc").mkdir()
            (self.tools / "dxc/release.txt").write_text(dxc.group(1))

    def script(self, text, sha=None):
        self.sha = sha or self.sha
        text = re.sub(r"\$MsysSha256 = '\w+'", f"$MsysSha256 = '{self.sha}'", text)
        text = text.replace(" -WindowStyle Hidden", "")  # (Windows' only)
        (self.dir / "tools/windows/toolchain.ps1").write_text(text, encoding="utf-8")

    def package(self, name, *files, version="1-1", depends=None):
        d = self.dir / "pkg"
        shutil.rmtree(d, ignore_errors=True)
        for f in files:
            (d / f).parent.mkdir(parents=True, exist_ok=True)
            (d / f).write_text(f"{name} {version}")
        info = f"pkgname = {P}{name}\npkgver = {version}\narch = any\nsize = 1\n" + (f"depend = {P}{depends}\n" if depends else "")
        (d / ".PKGINFO").write_text(info)
        out = self.repo / f"{P}{name}-{version}-any.pkg.tar.gz"
        subprocess.run(["bsdtar", "-czf", out, "-C", d, ".PKGINFO", *sorted({f.split("/")[0] for f in files})], check=True)
        subprocess.run(["repo-add", "-q", self.repo / "clang64.db.tar.gz", out], check=True, stdout=subprocess.DEVNULL,
                       stderr=subprocess.DEVNULL)

    def run_script(self, ok=True):
        (self.dir / "pacman.log").unlink(missing_ok=True)
        (self.tools / "pacman.log").unlink(missing_ok=True)
        r = subprocess.run([PWSH, "-NoProfile", "-File", self.dir / "tools/windows/toolchain.ps1"], capture_output=True, text=True)
        self.assertEqual(r.returncode == 0, ok, r.stdout + r.stderr)
        self.assertNotIn("toolchain.ps1:", r.stderr)  # (an error of the script itself)
        log = self.tools / "pacman.log"
        self.installs = [l for l in (log.read_text().splitlines() if log.exists() else []) if l.startswith("-S") and l != "-Slq"]
        return r.stdout

    def pacman(self, *args):
        return subprocess.run([self.msys / "usr/bin/pacman.exe", *args], capture_output=True, text=True)

    def whole(self):
        """Everything asked for is there, with its library, and pacman finds nothing wrong."""
        names = [P + n for n in self.wanted + ["libs"]]
        self.assertEqual(self.pacman("-T", *names).stdout, "")
        check = self.pacman("-Qk")
        self.assertEqual((check.returncode, check.stderr), (0, ""))
        self.assertEqual(self.pacman("-Dk").returncode, 0)
        self.assertFalse((self.tools / "packages-pending.txt").exists())
        self.assertTrue((self.tools / "toolchain-done.txt").exists())
        self.assertFalse(self.sfx.exists())

    def unpackings(self):
        return (self.dir / "unpacked").read_text().count("unpacked")

    def stop_in(self, name):
        """As pacman stopped while it wrote that package's files: its record begun, some of its files there."""
        record = next(self.local.glob(f"{P}{name}-1-1"))
        (record / "desc").unlink()
        (record / "files").unlink()
        return record

    def test_a_folder_the_build_cannot_be_in(self):
        whole = self.dir
        for name, bad in (("R&C (test)", "&"), ("a^b", "^"), ("a;b", ";"), ("a[b]", "["), ("a(b)", "("), ("a,b", ","), ("a=b", "="),
                          ("Jeux (été)", "letters"), ("a (b), c=d", None), ("O'Neil!%", None), ("a]b", None)):
            self.dir = whole / name
            shutil.copytree(whole / "tools", self.dir / "tools")
            script = self.dir / "tools/windows/toolchain.ps1"
            text = script.read_text(encoding="utf-8").replace("# One setup at a time", "exit 0\n# One setup at a time")
            script.write_text(text, encoding="utf-8")
            r = subprocess.run([PWSH, "-NoProfile", "-File", script], capture_output=True, text=True)
            self.assertEqual(r.returncode, 1 if bad else 0, name + r.stdout + r.stderr)
            self.assertIn(bad or "", r.stdout)
            self.assertFalse((self.dir / ".toolchain").exists())
        self.dir = whole

    def test_a_folder_with_an_apostrophe(self):
        self.run_script()
        self.whole()

    def test_first_setup_then_nothing_to_do(self):
        self.run_script()
        self.whole()
        self.run_script()
        self.assertEqual(self.installs, [])
        self.assertEqual(self.unpackings(), 1)

    def test_stopped_in_a_package_asked_for(self):
        self.run_script()
        self.stop_in("clang")
        (self.msys / "clang64/bin/clang++.exe").unlink()
        self.run_script()
        self.whole()
        self.assertTrue((self.msys / "clang64/bin/clang++.exe").exists())

    def test_stopped_in_a_library(self):
        self.run_script()
        self.stop_in("libs")
        (self.msys / "clang64/lib/libs.a").unlink()
        self.run_script()
        self.whole()
        self.assertTrue((self.msys / "clang64/lib/libs.a").exists())
        self.assertIn("dependency", self.pacman("-Qi", P + "libs").stdout)
        self.assertIn("Explicitly", self.pacman("-Qi", P + "clang").stdout)

    def test_record_of_zeros_after_a_power_cut(self):
        self.run_script()
        next(self.local.glob(f"{P}cmake-1-1")).joinpath("desc").write_bytes(b"\0" * 300)
        self.run_script()
        self.whole()

    def test_repair_stopped_or_offline_is_taken_up_again(self):
        self.run_script()
        self.stop_in("libs")
        (self.tools / "offline").touch()
        self.assertIn("Installing the tools failed", self.run_script(ok=False))
        (self.tools / "offline").unlink()
        self.run_script()
        self.whole()

    def test_stopped_between_two_packages(self):
        """An upgrade that did only some of its packages: only the note tells."""
        self.run_script()
        self.package("libs", "clang64/lib/libs.a", version="2-1")
        (self.tools / "packages-pending.txt").touch()
        self.run_script()
        self.whole()
        self.assertEqual((self.msys / "clang64/lib/libs.a").read_text(), "libs 2-1")

    def test_a_package_msys2_no_longer_has(self):
        self.run_script()
        (self.tools / "packages-pending.txt").write_text(P + "gone\n" + P + "libs\n")
        self.run_script()
        self.whole()

    def test_stopped_while_unpacking(self):
        (self.msys / "usr/bin").mkdir(parents=True)
        shutil.copy(self.dir / "base/msys64/usr/bin/bash.exe", self.msys / "usr/bin")  # (bash there, pacman not yet)
        self.run_script()
        self.whole()

    def test_stopped_in_the_first_update(self):
        self.run_script()
        (self.msys / STAMP).unlink()
        (self.tools / "packages-pending.txt").touch()
        self.put_sfx()
        self.run_script()
        self.whole()
        self.assertEqual(self.unpackings(), 2)

    def test_first_update_that_failed_goes_on_from_there(self):
        self.run_script()
        (self.msys / STAMP).unlink()
        (self.tools / "offline").touch()
        self.put_sfx()
        self.run_script(ok=False)
        (self.tools / "offline").unlink()
        self.run_script()
        self.whole()
        self.assertEqual(self.unpackings(), 1)

    def test_shell_broken_by_an_update_of_itself(self):
        self.run_script()
        (self.msys / "usr/bin/broken").touch()
        (self.tools / "packages-pending.txt").touch()
        self.put_sfx()
        self.run_script()
        self.whole()
        self.assertEqual(self.unpackings(), 2)

    def test_a_new_version_needs_one_more_package(self):
        self.run_script()
        before = (self.tools / "toolchain-done.txt").read_text()
        self.package("newtool", "clang64/bin/newtool.exe")
        self.wanted.append("newtool")
        self.script(SCRIPT.replace("$Packages = @('python',", "$Packages = @('newtool', 'python',"))
        (self.tools / "core-update").touch()  # (MSYS2's own core updated first: pacman ends before the packages)
        self.run_script()
        self.whole()
        self.assertTrue((self.msys / "clang64/bin/newtool.exe").exists())
        self.assertNotEqual((self.tools / "toolchain-done.txt").read_text(), before)


if __name__ == "__main__":
    unittest.main()

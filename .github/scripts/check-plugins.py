#!/usr/bin/env python3
"""Fab-style readiness checks for the plugins. No engine needed.

Our reading of what Fab and the Marketplace ask of a code plugin, plus the mistakes that break a plugin for someone who
installs it. It is NOT Fab's validator: a pass here does not mean Fab accepts the plugin. Errors fail the job,
warnings are printed. Run: python3 .github/scripts/check-plugins.py
"""
import json, re, struct, subprocess, sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
ENGINE_PLUGINS = {"OnlineSubsystem", "OnlineSubsystemUtils"}  # plugins that ship with the engine
errors, warnings = [], []
err = lambda m: errors.append(m)
warn = lambda m: warnings.append(m)

tracked = subprocess.run(["git", "ls-files", "Plugins"], cwd=ROOT, capture_output=True, text=True, check=True).stdout.split()
plugins = {p.stem: p for p in sorted((ROOT / "Plugins").glob("*/*.uplugin"))}
module_owner = {}  # module name -> plugin
deps = {}

for name, up in plugins.items():
    d = up.parent
    try:
        j = json.loads(up.read_text(encoding="utf-8-sig"))
    except ValueError as e:
        err(f"{name}: .uplugin is not valid JSON ({e})"); continue
    for k in ("FileVersion", "VersionName", "FriendlyName", "Description", "Category", "CreatedBy", "CreatedByURL", "Modules"):
        if not j.get(k): err(f"{name}: .uplugin is missing {k}")
    for k in ("DocsURL", "SupportURL"):
        if not j.get(k): warn(f"{name}: .uplugin has no {k} (Fab listings show it)")
    if j.get("IsExperimentalVersion"): warn(f"{name}: IsExperimentalVersion is set (fine for alpha; clear before a stable release)")
    if j.get("Installed"): err(f"{name}: Installed must be false in source (the packager sets it)")

    icon = d / "Resources" / "Icon128.png"
    if not icon.exists(): err(f"{name}: Resources/Icon128.png is missing")
    else:
        b = icon.read_bytes()
        if b[:8] != b"\x89PNG\r\n\x1a\n" or struct.unpack(">II", b[16:24]) != (128, 128): err(f"{name}: Icon128.png is not a 128x128 PNG")
    if not (d / "README.md").exists() and name != "ImmutableCommon": warn(f"{name}: no README.md")

    for m in j.get("Modules", []):
        module_owner[m["Name"]] = name
        cs = list((d / "Source").glob(f"**/{m['Name']}.Build.cs"))
        if not cs: err(f"{name}: module {m['Name']} has no {m['Name']}.Build.cs")
        elif "PCHUsage" not in cs[0].read_text(): warn(f"{name}: {m['Name']}.Build.cs sets no PCHUsage (include-what-you-use expected)")
    deps[name] = {p["Name"] for p in j.get("Plugins", [])}
    for dep in deps[name]:
        if dep not in plugins and dep not in ENGINE_PLUGINS: err(f"{name}: depends on {dep}, which is not in this repository")

    files = [f for f in tracked if f.startswith(f"Plugins/{name}/")]
    for f in files:
        if re.search(r"\.(dll|so|a|lib|jar|aar|dylib|exe|pdb)$", f, re.I): err(f"{name}: binary file tracked: {f}")
        if re.search(r"(^|/)(Binaries|Intermediate|Saved)/", f): err(f"{name}: build output tracked: {f}")
        if re.search(r"\.(h|cpp|cs|mm|java|xml|ini|md|inc|c)$", f):
            t = (ROOT / f).read_text(errors="replace")
            if re.search(r"/Users/|[A-Z]:\\\\Users|/home/[a-z]+/", t) and not f.endswith(".md"): err(f"{name}: absolute user path in {f}")
            if f.endswith(".h") and "/Public/" in f and "#pragma once" not in t: err(f"{name}: public header without #pragma once: {f}")
    for tp in {Path(f).parent for f in files if "/ThirdParty/" in f}:
        if not any(re.search(r"licen[sc]e|copying", Path(f).name, re.I) for f in tracked if Path(f).parent == tp):
            warn(f"{name}: {tp} holds third-party code without a licence file next to it")

# A plugin whose Build.cs names another plugin's module must list that plugin, or it fails to load in a project that
# only enabled this one.
for name, up in plugins.items():
    for cs in (up.parent / "Source").glob("**/*.Build.cs"):
        t = cs.read_text()
        for m, owner in module_owner.items():
            if owner != name and re.search(rf'"{m}"', t) and owner not in deps.get(name, set()):
                err(f"{name}: {cs.name} uses module {m} but the .uplugin does not list plugin {owner}")

def cycle(n, seen=()):
    return n in seen or any(cycle(d, seen + (n,)) for d in deps.get(n, ()) if d in deps)
for n in deps:
    if cycle(n): err(f"{n}: plugin dependency cycle")

versions = {n: json.loads(p.read_text(encoding="utf-8-sig")).get("VersionName") for n, p in plugins.items()}
if len(set(versions.values())) > 1: warn(f"plugin VersionName values differ: {versions}")
ver = (ROOT / "VERSION").read_text().strip()
if any(v and not ver.startswith(v) and v.replace('-', '.') != ver for v in versions.values()):
    warn(f"plugin VersionName does not match VERSION ({ver}); the release flow does not update the .uplugin files")
if not (ROOT / "LICENSE").exists(): err("no LICENSE at the repository root")

for w in warnings: print("warning:", w)
for e in errors: print("error:", e)
print(f"{len(plugins)} plugins checked: {len(errors)} errors, {len(warnings)} warnings")
sys.exit(1 if errors else 0)

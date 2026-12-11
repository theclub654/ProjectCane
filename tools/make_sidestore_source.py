#!/usr/bin/env python3
"""Generate a SideStore/AltStore source (source.json) from this repo's GitHub releases.

Usage: make_sidestore_source.py OWNER/REPO OUT.json [--min-ios 16.0]
Needs the `gh` CLI (GH_TOKEN set in CI). Lists the newest releases that carry an .ipa asset.
"""
import json, subprocess, sys, argparse

ap = argparse.ArgumentParser()
ap.add_argument("repo")
ap.add_argument("out")
ap.add_argument("--min-ios", default="15.0")
ap.add_argument("--branch", default="ios-port")
ap.add_argument("--max", type=int, default=15)
a = ap.parse_args()

rels = json.loads(subprocess.check_output(
    ["gh", "api", f"repos/{a.repo}/releases?per_page=40"], text=True))

versions = []
for r in rels:
    if r.get("draft"):
        continue
    ipa = next((x for x in r["assets"] if x["name"].endswith(".ipa")), None)
    if not ipa:
        continue
    notes = (r.get("body") or "").split("## Install")[0].replace("## Changelog", "").strip()
    versions.append({
        "version": r["tag_name"].lstrip("v"),
        "buildVersion": r["tag_name"].lstrip("v"),
        "date": r["published_at"],
        "localizedDescription": notes or "Pre-release build.",
        "downloadURL": ipa["browser_download_url"],
        "size": ipa["size"],
        "minOSVersion": a.min_ios,
    })
    if len(versions) >= a.max:
        break

if not versions:
    sys.exit("no releases with an .ipa found")

raw = f"https://raw.githubusercontent.com/{a.repo}/{a.branch}"
icon = f"{raw}/ios/Assets.xcassets/AppIcon.appiconset/icon-1024.png"
latest = versions[0]

src = {
    "name": "ProjectCane",
    "identifier": "com.projectcane.source",
    "subtitle": "Sly Cooper and the Thievius Raccoonus, iOS port",
    "description": "Unofficial iOS build of ProjectCane. You must supply your own game disc image; no game data is included.",
    "iconURL": icon,
    "website": f"https://github.com/{a.repo}",
    "apps": [{
        "name": "ProjectCane",
        "bundleIdentifier": "com.projectcane.ios",
        "developerName": "ProjectCane iOS port",
        "subtitle": "Sly 1 PC port for iPhone",
        "localizedDescription": "Fan-made iOS port of ProjectCane. Bring your own NTSC-U disc image; the game extracts its assets on the device.",
        "iconURL": icon,
        "tintColor": "1B2A4A",
        "category": "games",
        # legacy single-version fields (older clients) plus the versions list
        "version": latest["version"],
        "versionDate": latest["date"],
        "versionDescription": latest["localizedDescription"],
        "downloadURL": latest["downloadURL"],
        "size": latest["size"],
        "minOSVersion": a.min_ios,
        "versions": versions,
        "appPermissions": {"entitlements": [], "privacy": {}},
    }],
    "news": [],
}
json.dump(src, open(a.out, "w"), indent=2)
print(f"wrote {a.out} with {len(versions)} version(s), latest {latest['version']}")

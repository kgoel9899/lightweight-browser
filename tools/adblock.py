#!/usr/bin/env python3
"""Turns EasyList and EasyPrivacy into the rules that Feather's ad blocker gives to the engine.

    git clone --depth 1 https://github.com/easylist/easylist /tmp/easylist
    python3 tools/adblock.py /tmp/easylist        writes shared/adblock/rules.json and shared/adblock.zip

The engine checks the rules itself, in its network code, so no script runs and no request waits for Feather. Plain
"block this domain" lines are merged into a few rules, which keeps the engine's index small.
"""
import json, re, subprocess, sys, zipfile
from pathlib import Path

ADS = ["adservers", "general_block", "general_block_dimensions", "specific_block", "thirdparty", "allowlist", "allowlist_dimensions"]
TRACKERS = ["trackingservers", "trackingservers_general", "trackingservers_international", "trackingservers_mining", "trackingservers_notifications",
            "trackingservers_thirdparty", "general", "thirdparty", "thirdparty_international", "specific", "specific_international",
            "allowlist", "allowlist_international"]
TYPES = {"script": "script", "image": "image", "stylesheet": "stylesheet", "xmlhttprequest": "xmlhttprequest", "subdocument": "sub_frame",
         "object": "object", "media": "media", "font": "font", "websocket": "websocket", "ping": "ping", "other": "other"}
HOST = re.compile(r"^[a-z0-9]([a-z0-9.-]*[a-z0-9])?\.[a-z0-9-]{2,}$")
here = Path(__file__).resolve().parent.parent / "shared"


def convert(line):
    """One line of the list as (is it a plain domain?, rule), or None if the engine has nothing like it."""
    allow = line.startswith("@@")
    text = line[2:] if allow else line
    options = ""
    if (i := text.rfind("$")) >= 0 and not text.endswith("/"):
        text, options = text[:i], text[i + 1:]
    if re.search(r"#@?[?$%]?#", text) or (text.startswith("/") and text.endswith("/") and len(text) > 1):
        return None
    c, kinds, not_kinds, whole = {}, [], [], False
    for o in filter(None, options.split(",")):
        name, _, value = o.partition("=")
        no = name.startswith("~")
        name = name.lstrip("~")
        if name == "third-party":
            c["domainType"] = "firstParty" if no else "thirdParty"
        elif name == "domain":
            yes = [d for d in value.split("|") if not d.startswith("~")]
            good = [d for d in yes if HOST.match(d)]
            if yes and not good:
                return None
            if good:
                c["initiatorDomains"] = sorted(set(good))
            if rest := [d[1:] for d in value.split("|") if d.startswith("~") and HOST.match(d[1:])]:
                c["excludedInitiatorDomains"] = sorted(set(rest))
        elif name in TYPES:
            (not_kinds if no else kinds).append(TYPES[name])
        elif name == "document" and allow and not no:
            whole = True
        elif name == "match-case":
            c["isUrlFilterCaseSensitive"] = True
        elif name == "popup" and not no and options != "popup":
            continue
        else:
            return None
    if whole:
        kinds = ["main_frame", "sub_frame"]
    if kinds:
        c["resourceTypes"] = sorted(set(kinds))
    elif not_kinds:
        c["excludedResourceTypes"] = sorted(set(not_kinds) | {"main_frame"})
    rule = {"priority": 2 if allow else 1, "action": {"type": "allowAllRequests" if whole else "allow" if allow else "block"}, "condition": c}
    if (m := re.match(r"^\|\|([^/^*|]+)\^?$", text)) and HOST.match(m[1]):
        return m[1], rule
    text = text.strip("*")
    if not text.isascii() or text.startswith("||*") or (len(text.strip("|^")) < 4 and "initiatorDomains" not in c):
        return None
    if text:
        c["urlFilter"] = text
    elif not c:
        return None
    return None, rule


def main(source):
    rules, domains, skipped = [], {}, 0
    files = [f"easylist/easylist_{n}.txt" for n in ADS] + [f"easyprivacy/easyprivacy_{n}.txt" for n in TRACKERS]
    for f in files:
        for line in (source / f).read_text("utf-8").splitlines():
            line = line.strip()
            if not line or line[0] in "![":
                continue
            r = convert(line)
            if r is None:
                skipped += 1
            elif r[0]:
                domains.setdefault(json.dumps(r[1], sort_keys=True), set()).add(r[0])
            else:
                rules.append(r[1])
    out = []
    for key, hosts in domains.items():
        rule = json.loads(key)
        # A domain covers its subdomains.
        rule["condition"]["requestDomains"] = sorted(h for h in hosts if not any(h[i + 1:] in hosts for i, ch in enumerate(h) if ch == "."))
        out.append(rule)
    seen = set()
    for r in out + rules:
        seen.add(json.dumps(r, sort_keys=True))
    out = [{"id": i + 1, **json.loads(s)} for i, s in enumerate(sorted(seen))]
    commit = subprocess.run(["git", "-C", source, "log", "-1", "--format=%cs"], capture_output=True, text=True).stdout.strip()
    (here / "adblock/rules.json").write_text("[" + ",\n".join(json.dumps(r, separators=(",", ":")) for r in out) + "]\n")
    with zipfile.ZipFile(here / "adblock.zip", "w", zipfile.ZIP_DEFLATED, compresslevel=9) as z:
        for f in sorted((here / "adblock").iterdir()):
            z.writestr(zipfile.ZipInfo(f.name, (2026, 1, 1, 0, 0, 0)), f.read_bytes(), zipfile.ZIP_DEFLATED, 9)
    print(f"{commit}: {len(out)} rules, {sum(len(h) for h in domains.values())} domains, {skipped} lines left out, {(here / 'adblock.zip').stat().st_size // 1024} KB")


main(Path(sys.argv[1]))

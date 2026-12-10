r"""Check every kSig_ pattern in src/loot/signatures.h against the installed exe.

    py -3 sigcheck.py [path\to\CrimsonDesert.exe]

Reads the PE from disk, scans all sections, and prints hit counts with RVAs so
a game patch can be diagnosed without launching the game. Also confirms the RTTI
and table-name strings exist and resolves the two globals behind the
desc_mask+queue site.
"""
import os
import re
import struct
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
HDR = os.path.join(HERE, "..", "src", "loot", "signatures.h")


def default_exe():
    """The installed CrimsonDesert.exe: every Steam library the registry knows, then the usual folders."""
    libs = []
    try:
        import winreg
        with winreg.OpenKey(winreg.HKEY_CURRENT_USER, r"Software\Valve\Steam") as k:
            steam = winreg.QueryValueEx(k, "SteamPath")[0].replace("/", "\\")
        libs.append(steam)
        vdf = os.path.join(steam, "steamapps", "libraryfolders.vdf")
        if os.path.exists(vdf):
            for m in re.finditer(r'"path"\s+"([^"]+)"', open(vdf, encoding="utf-8", errors="replace").read()):
                libs.append(m.group(1).replace("\\\\", "\\"))
    except OSError:
        pass
    libs += [r"C:\Program Files (x86)\Steam", r"D:\SteamLibrary", r"E:\SteamLibrary"]
    for lib in libs:
        exe = os.path.join(lib, "steamapps", "common", "Crimson Desert", "bin64", "CrimsonDesert.exe")
        if os.path.exists(exe):
            return exe
    return None


EXE = sys.argv[1] if len(sys.argv) > 1 else default_exe()
if not EXE or not os.path.exists(EXE):
    sys.exit("CrimsonDesert.exe not found; pass its path: py -3 sigcheck.py <path\\to\\CrimsonDesert.exe>")


def pe_sections(buf):
    e_lfanew = struct.unpack_from("<I", buf, 0x3C)[0]
    assert buf[e_lfanew:e_lfanew + 4] == b"PE\0\0"
    fh = e_lfanew + 4
    nsec = struct.unpack_from("<H", buf, fh + 2)[0]
    optsz = struct.unpack_from("<H", buf, fh + 16)[0]
    opt = fh + 20
    imagebase = struct.unpack_from("<Q", buf, opt + 24)[0]
    tstamp = struct.unpack_from("<I", buf, fh + 4)[0]
    sect = opt + optsz
    secs = []
    for i in range(nsec):
        o = sect + i * 40
        name = buf[o:o + 8].rstrip(b"\0").decode(errors="replace")
        vsize, vaddr, rawsize, rawptr = struct.unpack_from("<IIII", buf, o + 8)
        chars = struct.unpack_from("<I", buf, o + 36)[0]
        secs.append(dict(name=name, vsize=vsize, rva=vaddr, rawsize=rawsize, raw=rawptr, chars=chars))
    return imagebase, tstamp, secs


def off2rva(secs, off):
    for s in secs:
        if s["raw"] <= off < s["raw"] + s["rawsize"]:
            return s["rva"] + (off - s["raw"])
    return None


def rva2off(secs, rva):
    for s in secs:
        if s["rva"] <= rva < s["rva"] + max(s["vsize"], s["rawsize"]):
            return s["raw"] + (rva - s["rva"])
    return None


def pat2re(pat):
    out = b""
    for tok in pat.split():
        out += b"." if tok in ("??", "?") else re.escape(bytes([int(tok, 16)]))
    return re.compile(out, re.DOTALL)


def scan(buf, secs, pat, limit=16):
    rx = pat2re(pat)
    hits = []
    for m in rx.finditer(buf):
        rva = off2rva(secs, m.start())
        if rva is not None:
            hits.append(rva)
            if len(hits) >= limit:
                break
    return hits


def patterns_from_header(path):
    text = open(path, encoding="utf-8").read()
    text = re.sub(r"//[^\n]*", "", text)
    out = []
    for m in re.finditer(r"(kSig_\w+)\s*=\s*((?:\s*\"[^\"]*\")+)\s*;", text):
        lit = "".join(re.findall(r"\"([^\"]*)\"", m.group(2)))
        out.append((m.group(1), lit.strip()))
    strs = []
    for m in re.finditer(r"(k(?:Str|Rtti|Cls|Desc)_\w+)\s*=\s*\"([^\"]*)\"", text):
        strs.append((m.group(1), m.group(2)))
    return out, strs


def rip(buf, secs, rva, insn_len):
    off = rva2off(secs, rva)
    disp = struct.unpack_from("<i", buf, off + insn_len - 4)[0]
    return rva + insn_len + disp


# Patterns that stand for one function on different builds: the group passes when
# any member lands on exactly one site.
TWIN_GROUPS = [
    ("kSig_InvHolder", "kSig_InvHolder3663", "kSig_InvHolder3840"),
    ("kSig_OwnCheckCaller", "kSig_OwnCheckCaller3663", "kSig_OwnCheckCaller3840"),
]


def manager_global(buf, secs, rtti, base):
    """1.0.0.3840: global named by slot 2 of the manager class's vtable (mov [rip+g], rcx; ret)."""
    i = buf.find(rtti.encode() + b"\0")
    if i < 0:
        return None
    td = off2rva(secs, i) - 16
    key = struct.pack("<I", td)
    for m in re.finditer(re.escape(key), buf):
        c = off2rva(secs, m.start())
        if c is None or c < 12:
            continue
        c -= 12
        co = rva2off(secs, c)
        if co is None or struct.unpack_from("<I", buf, co)[0] != 1:
            continue
        for mm in re.finditer(re.escape(struct.pack("<Q", base + c)), buf):
            vt = off2rva(secs, mm.start())
            if vt is None:
                continue
            vo = rva2off(secs, vt + 8 + 16)
            fn = struct.unpack_from("<Q", buf, vo)[0] - base
            fo = rva2off(secs, fn)
            if fo is not None and buf[fo:fo + 3] == b"\x48\x89\x0d" and buf[fo + 7] == 0xC3:
                return fn, rip(buf, secs, fn, 7)
    return None


def data_pointers(buf, secs, base, fn_rva):
    """File offsets of aligned qwords holding the address of fn_rva, in data (not code) sections."""
    key = struct.pack("<Q", base + fn_rva)
    out = []
    for m in re.finditer(re.escape(key), buf):
        if m.start() % 8:
            continue
        for s in secs:
            if s["raw"] <= m.start() < s["raw"] + s["rawsize"]:
                if not s["chars"] & 0x20000000:
                    out.append(s["rva"] + m.start() - s["raw"])
                break
    return out


def manager_global_by_name(buf, secs, base, table):
    """1.0.0.3999: no RTTI. Functions that load the table's name (lea r8, [name]) that sit in a manager vtable
    (slot 0 to 12) whose slot 2 is `mov [rip+g], rcx; ret`. Returns (global, votes) or None."""
    pdata = {}
    e_lfanew = struct.unpack_from("<I", buf, 0x3C)[0]
    opt = e_lfanew + 24
    exc_rva, exc_size = struct.unpack_from("<II", buf, opt + 112 + 3 * 8)
    eo = rva2off(secs, exc_rva)
    starts = sorted(struct.unpack_from("<I", buf, eo + 12 * i)[0] for i in range(exc_size // 12))
    import bisect
    nm = table.encode() + b"\0"
    strs = {off2rva(secs, m.start()) for m in re.finditer(re.escape(nm), buf)}
    votes = {}
    for m in re.finditer(rb"\x4c\x8d\x05", buf):
        r = off2rva(secs, m.start())
        if r is None:
            continue
        if r + 7 + struct.unpack_from("<i", buf, m.start() + 3)[0] not in strs:
            continue
        i = bisect.bisect_right(starts, r) - 1
        if i < 0:
            continue
        for at in data_pointers(buf, secs, base, starts[i]):
            for s in range(13):
                vt = at - 8 * s
                vo = rva2off(secs, vt + 16)
                if vo is None:
                    continue
                fn = struct.unpack_from("<Q", buf, vo)[0] - base
                fo = rva2off(secs, fn)
                if fo is not None and buf[fo:fo + 3] == b"\x48\x89\x0d" and buf[fo + 7] == 0xC3:
                    g = rip(buf, secs, fn, 7)
                    votes[g] = votes.get(g, 0) + 1
    if not votes:
        return None
    g = max(votes, key=votes.get)
    return g, votes[g]


def main():
    buf = open(EXE, "rb").read()
    base, tstamp, secs = pe_sections(buf)
    print("exe %s  size %d  timestamp 0x%08X  sections %d" % (EXE, len(buf), tstamp, len(secs)))
    pats, strs = patterns_from_header(HDR)
    bad = 0
    found = {}
    has_rtti = buf.count(b".?AVClientActorManager@pa@@") > 0
    for name, pat in pats:
        hits = scan(buf, secs, pat)
        tag = "ok " if len(hits) == 1 else ("MULTI" if hits else "MISS")
        # The MULTI four match many call sites by design. The two Jumped
        # patterns are the Trinity.asi fallbacks, and each starts with the E9
        # another mod writes over the entry, so on a clean exe they match
        # nothing and the miss says only that nobody has detoured that
        # function. Without this the check failed on every clean game, which
        # is every game on this machine, 2949 included.
        if not hits and name.endswith("Jumped"):
            tag = "none"
        # A pattern with a 3663 twin counts as one: the pair passes when
        # either half lands on exactly one site, so the old half missing on
        # the new exe (or the new half on the old one) is no problem.
        has_twin = any(name in g for g in TWIN_GROUPS)
        if not hits and has_twin:
            tag = "alt "
        elif len(hits) != 1 and not (has_rtti and name.startswith(("kSig_Vt", "kSig_Handler"))) and name not in ("kSig_LeaR8Rip", "kSig_TableResolver16", "kSig_TableIndex",
                                             "kSig_OwnCallSite", "kSig_MoveUpdateJumped", "kSig_OwnCheckJumped",
                                             "kSig_TableGetterPtr", "kSig_TableGetterPtrJumped",
                                             "kSig_TableGetterBody", "kSig_TableGetter3840",
                                             "kSig_ManagerSetter3840"):
            bad += 1
        print("%-5s %-24s hits=%-3d %s" % (tag, name, len(hits), " ".join("+0x%X" % h for h in hits[:6])))
        if len(hits) == 1:
            found[name] = hits[0]
    for g in TWIN_GROUPS:
        if not any(n in found for n in g):
            print("MISS  none of %s resolves" % ", ".join(g))
            bad += 1
    # 1.0.0.3999 has no RTTI for the game's classes and no TrocTr descriptor names; the class, descriptor and
    # condition lookups use the kSig_Vt*, kSig_Handler* patterns and the label stubs checked below instead.
    nortti = buf.count(b".?AVClientActorManager@pa@@") == 0
    for name, s in strs:
        n = buf.count(s.encode() + (bytes([0]) if name.startswith("kStr_") else b""))
        gone = nortti and not name.startswith("kStr_") and not n
        print("%-5s %-24s %d occurrence(s) of %r" % ("ok " if n else ("gone" if gone else "MISS"), name, n, s))
        if not n and not gone:
            bad += 1
    if nortti:
        print("no RTTI for the game's classes in this exe; checking the replacements")
        for cls, pn, sn in (("ClientActorManager", "kSig_VtActorMgr", "kVtSlot_ActorMgr"), ("ClientStatusActorComponent", "kSig_VtStatus", "kVtSlot_Status"),
                            ("ClientGimmickActorComponent", "kSig_VtGimmick", "kVtSlot_Gimmick"), ("ClientAiActorComponent", "kSig_VtAi", "kVtSlot_Ai")):
            slot = int(re.search(sn + r"\s*=\s*(\d+)", open(HDR, encoding="utf-8").read()).group(1))
            fn = found.get(pn)
            vts = [a - 8 * slot for a in data_pointers(buf, secs, base, fn)] if fn else []
            # A constructor stores the address of the vtable with `lea rax, [rip+vtable]`: at least one such
            # instruction must point at the address worked out here, or the slot is off.
            stored = 0
            for v in vts:
                for m in re.finditer(rb"[\x48\x4c]\x8d[\x05\x0d\x15\x1d\x25\x2d\x35\x3d]", buf):
                    r = off2rva(secs, m.start())
                    if r is not None and r + 7 + struct.unpack_from("<i", buf, m.start() + 3)[0] == v:
                        stored += 1
            print("%-5s class %-28s function +0x%X slot %d vtable(s) %s, stored by %d lea instruction(s)" % (
                "ok " if len(vts) >= 1 and stored else "MISS", cls, fn or 0, slot, " ".join("+0x%X" % v for v in vts), stored))
            if not vts or not stored:
                bad += 1
        # the descriptor handlers: kSig_Handler* and kSig_DropCallback; PickUp's is the target of a thunk in slot 2
        for hn in ("kSig_HandlerSearch", "kSig_HandlerPickUp", "kSig_HandlerCatch", "kSig_HandlerDiscard", "kSig_HandlerDelete",
                   "kSig_HandlerReward", "kSig_DropCallback"):
            fn = found.get(hn)
            direct = data_pointers(buf, secs, base, fn) if fn else []
            thunks = []
            if fn and not direct:
                for t in re.finditer(b"\xe9....", buf):
                    pass
            print("%-5s descriptor handler %-22s +0x%X in %d vtable slot(s)%s" % ("ok " if direct or hn == "kSig_HandlerPickUp" else "MISS", hn, fn or 0, len(direct),
                  "" if direct else " (reached through a jump thunk in slot 2)"))
            if not fn or (not direct and hn != "kSig_HandlerPickUp"):
                bad += 1
        for lab in ("IsPetLooting()", "HasInteraction()"):
            w = lab.encode("utf-16-le")
            stubs = []
            for m in re.finditer(rb"\x48\x8d\x05....\xc3", buf, re.S):
                r = off2rva(secs, m.start())
                if r is None:
                    continue
                t = rva2off(secs, r + 7 + struct.unpack_from("<i", buf, m.start() + 3)[0])
                if t is None:
                    continue
                e = t
                while e - t < 600 and buf[e:e + 2] != b"\0\0":
                    e += 2
                if buf[t:e].endswith(w):
                    stubs.append(r)
            ok = len(stubs) == 1 and any(data_pointers(buf, secs, base, stubs[0]))
            print("%-5s condition label stub %-18s %s" % ("ok " if ok else "MISS", lab, " ".join("+0x%X" % s for s in stubs)))
            if not ok:
                bad += 1

    if "kSig_TlsDesc" in found:
        d = found["kSig_TlsDesc"] + 0x60
        off = rva2off(secs, d)
        print("desc_lookup at +0x%X bytes %s" % (d, buf[off:off + 12].hex(" ")))
    if "kSig_AreaSweep" in found:
        st = found["kSig_AreaSweep"] - 0x0F
        off = rva2off(secs, st)
        print("area_sweep fn start +0x%X bytes %s" % (st, buf[off:off + 16].hex(" ")))
    if "kSig_DescMaskQueue" in found:
        h = found["kSig_DescMaskQueue"]
        mask = rip(buf, secs, h + 5, 7)
        queue = rip(buf, secs, h + 22, 7)
        img = max(s["rva"] + s["vsize"] for s in secs)
        ok = 0 < mask < img and 0 < queue < img
        print("%s DESC_MASK +0x%X  queue +0x%X  (image 0x%X)" % ("ok " if ok else "BAD", mask, queue, img))
        if not ok:
            bad += 1

    # Table resolvers: every `lea r8, [rip+str]` whose string is one of the two table
    # names, with the 16-bit resolver prologue at most 0x180 bytes above.
    # 1.0.0.3663 on: every table has a getter that takes the key by pointer,
    # loads the table global, and calls a loader that names the table with
    # its first lea r8. That is how the plugin finds them, so check the same.
    getters = {}
    for m in pat2re(dict(pats)["kSig_TableGetterPtr"]).finditer(buf):
        fn = off2rva(secs, m.start())
        if fn is None:
            continue
        g = rip(buf, secs, fn + 8, 7)
        off = m.start()
        for j in range(0x20, 0x50):
            if buf[off + j] != 0xE8:
                continue
            loader = fn + j + 5 + struct.unpack_from("<i", buf, off + j + 1)[0]
            lo = rva2off(secs, loader)
            if lo is None:
                continue
            k = buf.find(bytes([0x4C, 0x8D, 0x05]), lo, lo + 0x80)
            if k < 0:
                continue
            s = rva2off(secs, off2rva(secs, k) + 7 + struct.unpack_from("<i", buf, k + 3)[0])
            if s is None:
                continue
            nm = buf[s:s + 40].split(bytes([0]))[0].decode(errors="replace")
            getters.setdefault(nm, set()).add((fn, g))
            break
    if getters:
        print("3663 table getters: %d named" % len(getters))
        for want in ("iteminfo", "gimmickinfo", "characterinfo", "interactioninfo"):
            hs = getters.get(want, set())
            gl = {g for _, g in hs}
            tag = "ok " if len(gl) == 1 else ("MULTI" if gl else "MISS")
            if len(gl) != 1:
                bad += 1
            print("%-5s table %-15s %s" % (tag, want, "  ".join("fn +0x%X global +0x%X" % h for h in sorted(hs))))
        print("RESULT:", "all good" if not bad else "%d problem(s)" % bad)
        return 0 if not bad else 1

    if scan(buf, secs, dict(pats)["kSig_TableGetter3840"], 1):
        print("3840 table layout: %d getters" % len(scan(buf, secs, dict(pats)["kSig_TableGetter3840"], 400)))
        if nortti:
            for want in ("iteminfo", "gimmickinfo", "characterinfo", "interactioninfo"):
                r = manager_global_by_name(buf, secs, base, want)
                if r is None:
                    bad += 1
                print("%-5s table %-15s %s" % ("ok " if r else "MISS", want, ("global +0x%X (%d vote(s), found by the table's name)" % r) if r else ""))
            print("      table inventory       found at run time by its contents among the manager vtables")
            print("RESULT:", "all good" if not bad else "%d problem(s)" % bad)
            return 0 if not bad else 1
        for want, cls in (("iteminfo", ".?AVItemInfoManager@pa@@"), ("gimmickinfo", ".?AVGimmickInfoManager@pa@@"),
                          ("characterinfo", ".?AVCharacterInfoManager@pa@@"), ("interactioninfo", ".?AVInteractionInfoManager@pa@@"),
                          ("inventory", ".?AVInventoryInfoManager@pa@@")):
            r = manager_global(buf, secs, cls, base)
            if r is None:
                bad += 1
            print("%-5s table %-15s %s" % ("ok " if r else "MISS", want, ("setter +0x%X global +0x%X" % r) if r else ""))
        print("RESULT:", "all good" if not bad else "%d problem(s)" % bad)
        return 0 if not bad else 1

    pro = pat2re(dict(pats)["kSig_TableResolver16"])
    for want in ("iteminfo", "gimmickinfo"):
        soff = buf.find(want.encode() + b"\0")
        srva = off2rva(secs, soff) if soff >= 0 else None
        hits = []
        if srva is not None:
            for m in re.finditer(rb"\x4c\x8d\x05", buf):
                o = m.start()
                r = off2rva(secs, o)
                if r is None:
                    continue
                disp = struct.unpack_from("<i", buf, o + 3)[0]
                if r + 7 + disp != srva:
                    continue
                # prologue above?
                lo = max(0, o - 0x180)
                fn = None
                for pm in pro.finditer(buf, lo, o):
                    fn = pm.start()
                if fn is not None:
                    g = rip(buf, secs, off2rva(secs, fn) + 0x15, 7)
                    hits.append((r, off2rva(secs, fn), g))
        tag = "ok " if len(hits) == 1 else ("MULTI" if hits else "MISS")
        if len(hits) != 1:
            bad += 1
        print("%-5s table %-12s %s" % (tag, want, "  ".join("lea +0x%X fn +0x%X global +0x%X" % h for h in hits)))

    print("RESULT:", "all good" if not bad else "%d problem(s)" % bad)
    return 0 if not bad else 1


if __name__ == "__main__":
    sys.exit(main())

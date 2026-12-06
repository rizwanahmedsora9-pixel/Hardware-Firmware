"""
The firmware images' sidecars: every image under dumps/ has a `<image>.json`
next to it with the facts about the box and the file. In Auto mode, a missing
adjacent sidecar can be recovered from the catalog by matching image SHA-256
(or legacy SHA-1), so renaming byte-identical firmware does not lose its board
profile. The sidecars describe the device (brand,
model, SoC and its family, demodulator, tuner, flash part, front-panel chip
and pins, IR coding), the image (kind: a dump read from a box or a
manufacturer's update, version, size, SHA-1, chunk layout), where it came from
(URL, site, author, date, whether a login is needed) and what the simulator
makes of it (boots / application / display, the panel's texts) -- and `desc`,
the notes on it as a list of paragraphs.  device.tunerModel, where the tuner
is known, is {"chip", "address" (7-bit, decimal)[, "xtalHz", "ifHz"]}: the
tuner model to put on its I2C bus (tuners.py) and, for an R820T, the
firmware's crystal and IF its frequency is decoded with.
device.demodModel, where the board carries an external demodulator the
simulator models, is {"chip", "address"} (demods.py): loadFile puts it on
the I2C bus.  device.gpioI2c, where the board's tuner or other chips hang on
an I2C bus the firmware bit-bangs over GPIO pins, is {"scl", "sda"} (GPIO
numbers; gpio_i2c.py: its slaves are the I2C devices the hardware masters
reach), and device.gpioPullUps the GPIO numbers of input pins the board
pulls up (status and fault lines that read high when nothing pulls them low;
an input pin nothing models reads 0 otherwise): loadFile attaches both.
device.chipId,
where a board's SoC reads another chip ID than its family's (chips/), is that
ID as a "0x...." string, the evidence in the notes.  device.otp, where a
board's firmware reads its chip's one-time-programmable memory for something
it must find there, is {"0x<offset>": "<hex bytes>"} (chips/m3821.Otp).
tests/test_dump_catalog.py checks
every sidecar against its image and against the code's own tables
(front_panel.PANELS, ir_remote.IR_CODINGS), and tools/dump_table.py renders
them as dumps/README.md. `image.sha256` is optional for older sidecars;
`simulator.irKeyTable` may store a firmware-derived VKEY-to-IR map when its
ROM table is not discoverable by the generic RAM scanner.
"""
import hashlib
import json
import os

from simulator import DUMPS_DIR, resolve_dump

IMAGE_SUFFIXES = (".bin", ".abs")
SCHEMA = {                      # the keys every sidecar has, and those of its sections
    "file": None,
    "device": ("brand", "model", "type", "board", "soc", "family", "demod", "tuner", "flash", "panel", "irCoding"),
    "image": ("kind", "version", "date", "size", "sha1", "layout"),
    "source": ("url", "site", "author", "date", "login", "note"),
    "simulator": ("boots", "application", "display", "panelText", "note"),
    "desc": None,
}


_OVERRIDES = {}                 # resolve_dump(dump) -> dict, JSON path, False (ignore sidecar), or absent
SIDECAR_AUTO = "Auto (same-image match)"
SIDECAR_NONE = "None (autodetect only)"


def _override_key(dump):
    return os.path.normcase(os.path.abspath(resolve_dump(dump)))


def set_override(dump, sidecar=None):
    """Override the sidecar `load(dump)` returns: `sidecar` may be a dict, a
    path to a `.json` file, `False` (ignore any sidecar on disk), or `None`
    (restore normal `<dump>.json` lookup)."""
    key = _override_key(dump)
    if sidecar is None:
        _OVERRIDES.pop(key, None)
    else:
        _OVERRIDES[key] = sidecar


def has_override(dump):
    """Whether `dump` currently has an active sidecar override via `set_override`."""
    return _override_key(dump) in _OVERRIDES


def sidecar_path(dump):
    """The sidecar of a dump named the way tests name them (simulator.resolve_dump)."""
    return resolve_dump(dump) + ".json"


_FILE_CACHE = {}                # normcase(abspath(json_path)) -> (mtime_ns, parsed_dict)
_IMAGE_HASH_CACHE = {}           # realpath -> (size, mtime_ns, sha1, sha256)
_SIDECAR_INDEX = None            # (signature, by_sha256, by_sha1)


def _load_json_file(path):
    k = os.path.normcase(os.path.abspath(path))
    try:
        mtime = os.stat(path).st_mtime_ns
    except OSError:
        _FILE_CACHE.pop(k, None)
        return None
    cached = _FILE_CACHE.get(k)
    if cached is not None and cached[0] == mtime:
        return cached[1]
    with open(path, encoding="utf-8") as f:
        data = json.load(f)
    _FILE_CACHE[k] = (mtime, data)
    return data


def _image_hashes(path):
    """Return cached (SHA-1, SHA-256) for the exact image bytes."""
    try:
        path = os.path.realpath(os.fspath(path))
        st = os.stat(path)
    except (OSError, TypeError, ValueError):
        return None
    key = os.path.normcase(path)
    cached = _IMAGE_HASH_CACHE.get(key)
    if cached is not None and cached[:2] == (st.st_size, st.st_mtime_ns):
        return cached[2], cached[3]
    h1, h256 = hashlib.sha1(), hashlib.sha256()
    try:
        with open(path, "rb") as f:
            for block in iter(lambda: f.read(1 << 20), b""):
                h1.update(block)
                h256.update(block)
    except OSError:
        return None
    result = (h1.hexdigest(), h256.hexdigest())
    _IMAGE_HASH_CACHE[key] = (st.st_size, st.st_mtime_ns, *result)
    return result


def _sidecar_hash_index():
    """Sidecars indexed by their declared image fingerprints, rebuilt on edits."""
    global _SIDECAR_INDEX
    paths = []
    for root, _dirs, files in os.walk(DUMPS_DIR):
        for name in files:
            if name.startswith("."):
                continue
            if name.lower().endswith(".json"):
                path = os.path.join(root, name)
                try:
                    st = os.stat(path)
                except OSError:
                    continue
                paths.append((os.path.realpath(path), st.st_size, st.st_mtime_ns))
    paths.sort()
    signature = tuple(paths)
    if _SIDECAR_INDEX is not None and _SIDECAR_INDEX[0] == signature:
        return _SIDECAR_INDEX

    by_sha256, by_sha1 = {}, {}
    for path, _size, _mtime in paths:
        data = _load_json_file(path)
        image = (data or {}).get("image") or {}
        sha256 = image.get("sha256")
        sha1 = image.get("sha1")
        if isinstance(sha256, str) and len(sha256) == 64:
            by_sha256.setdefault(sha256.lower(), []).append((path, data))
        if isinstance(sha1, str) and len(sha1) == 40:
            by_sha1.setdefault(sha1.lower(), []).append((path, data))
    _SIDECAR_INDEX = (signature, by_sha256, by_sha1)
    return _SIDECAR_INDEX


def matching_sidecar(dump):
    """Find a catalog sidecar for byte-identical content under another name.

    Returns ``{"path": sidecar_path, "algorithm": "SHA-256" or "SHA-1",
    "data": parsed_sidecar}``, or None. SHA-256 is preferred; SHA-1 is the
    compatibility fallback for older sidecars that predate SHA-256 metadata.
    An adjacent sidecar always takes precedence and is not reported here.
    """
    resolved = resolve_dump(dump)
    if os.path.isfile(resolved + ".json"):
        return None
    try:
        size = os.path.getsize(resolved)
    except OSError:
        return None
    hashes = _image_hashes(resolved)
    if hashes is None:
        return None
    sha1, sha256 = hashes
    _signature, by_sha256, by_sha1 = _sidecar_hash_index()
    for algorithm, candidates in (("SHA-256", by_sha256.get(sha256.lower(), [])),
                                  ("SHA-1", by_sha1.get(sha1.lower(), []))):
        for path, data in candidates:
            image = (data or {}).get("image") or {}
            # A declared SHA-256 mismatch is a hard no; only legacy sidecars
            # without SHA-256 fall back to their SHA-1 identity.
            if algorithm == "SHA-1" and image.get("sha256"):
                continue
            if image.get("size") == size:
                return {"path": path, "algorithm": algorithm, "data": data}
    return None


def _bundled_filename_profile(dump):
    """A profile explicitly marked for a filename, with no image hash gate.

    This is for shipped profiles such as ``dumps/repacked.abs.json``. An
    adjacent sidecar always wins; an ordinary catalog sidecar is never used
    by name unless it opts in with ``simulator.autoMatchFilename``.
    """
    basename = os.path.basename(resolve_dump(dump))
    if not basename:
        return None
    candidate = os.path.join(DUMPS_DIR, basename + ".json")
    if os.path.normcase(os.path.abspath(candidate)) == os.path.normcase(os.path.abspath(resolve_dump(dump) + ".json")):
        return None
    data = _load_json_file(candidate)
    simulator = (data or {}).get("simulator") or {}
    return data if simulator.get("autoMatchFilename") == basename else None


def load(dump):
    """The sidecar's contents (a dict), or None when the image has none.

    Auto mode checks an adjacent sidecar first, then a bundled profile that
    explicitly opts into matching this basename. Legacy content-addressed
    sidecar recovery is the last fallback.
    """
    resolved = resolve_dump(dump)
    key = os.path.normcase(os.path.abspath(resolved))
    if key in _OVERRIDES:
        ov = _OVERRIDES[key]
        if ov is False:
            return None
        if isinstance(ov, dict):
            return ov
        if isinstance(ov, str):
            return _load_json_file(ov)
    adjacent = _load_json_file(resolved + ".json")
    if adjacent is not None:
        return adjacent
    bundled = _bundled_filename_profile(resolved)
    if bundled is not None:
        return bundled
    match = matching_sidecar(resolved)
    return match["data"] if match else None


def images():
    """Every firmware image under dumps/ (sorted paths)."""
    out = []
    for root, _dirs, files in os.walk(DUMPS_DIR):
        for name in files:
            if name.lower().endswith(IMAGE_SUFFIXES):
                out.append(os.path.join(root, name))
    # by the path with "/" on every platform: with os.sep, "AMIKO MINI HD\\" sorts after
    # "AMIKO MINI HD265\\" on Windows but "AMIKO MINI HD/" before "AMIKO MINI HD265/" on
    # Linux, and dumps/README.md (tools/dump_table.py) must come out the same on both
    return sorted(out, key=lambda p: p.replace(os.sep, "/").lower())


def catalog():
    """[(image path, sidecar dict or None)] for every image."""
    return [(path, load(path)) for path in images()]


def catalog_entries():
    """Build [(display_label, abs_path, sidecar_dict)] for every image in dumps/."""
    out = []
    for path, sc in catalog():
        rel = os.path.relpath(path, DUMPS_DIR).replace("\\", "/")
        dev = (sc or {}).get("device") or {}
        fam = dev.get("family") or "?"
        cid = dev.get("chipId")
        tag = f"{fam} ({cid})" if cid else fam
        out.append((f"{rel}  [{tag}]", path, sc))
    return out


def resolve_catalog_dump(name, entries=None):
    """Resolve a combobox label, file path, or case-insensitive substring against catalog."""
    entries = entries if entries is not None else catalog_entries()
    for label, path, _sc in entries:
        if name == label:
            return path
    resolved = resolve_dump(name)
    if os.path.exists(resolved):
        return resolved
    needle = name.lower()
    for label, path, _sc in entries:
        if needle in label.lower() or needle in os.path.basename(path).lower():
            return path
    return name


def catalog_label_for(dump, entries=None):
    """Return the catalog display label matching `dump`, or `dump` when outside dumps/."""
    entries = entries if entries is not None else catalog_entries()
    try:
        resolved = _override_key(dump)
        for label, path, _sc in entries:
            if os.path.normcase(os.path.abspath(path)) == resolved:
                return label
    except Exception:
        pass
    return dump


def default_dump(fallback="dump_maciej.bin"):
    """Pick the default firmware image to auto-load when a GUI starts without
    a CLI path: `dumps/LATEST.txt` first, then the highest-numbered
    `firmware_NNNN.abs` under `dumps/`, then `ali_m3510c_fw.abs` /
    `repacked.abs`, then the first catalog image, else `fallback`."""
    marker = os.path.join(DUMPS_DIR, "LATEST.txt")
    if os.path.isfile(marker):
        try:
            with open(marker, encoding="utf-8") as f:
                name = f.read().strip()
            if name:
                cand = os.path.join(DUMPS_DIR, name)
                if os.path.isfile(cand):
                    return cand
        except OSError:
            pass
    imgs = images()
    if imgs:
        import re
        numbered = []
        for path in imgs:
            m = re.fullmatch(r"firmware_(\d{4,})\.(?:abs|bin)", os.path.basename(path), re.IGNORECASE)
            if m:
                numbered.append((int(m.group(1)), path))
        if numbered:
            numbered.sort(key=lambda item: item[0])
            return numbered[-1][1]
        for preferred in ("ali_m3510c_fw.abs", "repacked.abs", "firmware.abs"):
            for path in imgs:
                if os.path.basename(path).lower() == preferred:
                    return path
        return imgs[0]
    return fallback


def sidecar_presets(entries=None):
    """Build {display_label: sidecar_arg} for GUI sidecar selector comboboxes.

    Lists sidecars paired with images in dumps/ first, then any standalone
    sidecar `.json` profiles stored in dumps/ (e.g. archived build sidecars or
    reusable `autoMatchFilename` profiles) so every registered sidecar is
    visible and selectable from the GUI dropdown.
    """
    entries = entries if entries is not None else catalog_entries()
    presets = {SIDECAR_AUTO: None, SIDECAR_NONE: False}
    seen_paths = set()
    for _label, path, sc in entries:
        rel = os.path.relpath(path, DUMPS_DIR).replace("\\", "/")
        jpath = path + ".json"
        if os.path.isfile(jpath):
            dev = (sc or {}).get("device") or {}
            brand_model = f"{dev.get('brand', '')} {dev.get('model', '')}".strip()
            slabel = f"{brand_model} ({rel})" if brand_model else rel
            presets[slabel] = jpath
            seen_paths.add(os.path.normcase(os.path.abspath(jpath)))
    if os.path.isdir(DUMPS_DIR):
        extra = []
        for root, _dirs, files in os.walk(DUMPS_DIR):
            for name in files:
                if name.startswith(".") or not name.lower().endswith(".json"):
                    continue
                jpath = os.path.join(root, name)
                key = os.path.normcase(os.path.abspath(jpath))
                if key in seen_paths:
                    continue
                extra.append(jpath)
        for jpath in sorted(extra, key=lambda p: p.replace(os.sep, "/").lower()):
            try:
                sc = _load_json_file(jpath)
            except (OSError, ValueError):
                continue
            if not isinstance(sc, dict) or not (sc.get("device") or sc.get("simulator")):
                continue
            rel = os.path.relpath(jpath, DUMPS_DIR).replace("\\", "/")
            dev = sc.get("device") or {}
            sim = sc.get("simulator") or {}
            coding = dev.get("irCoding") or "?"
            tag = f"auto:{sim['autoMatchFilename']}" if sim.get("autoMatchFilename") else f"ir:{coding}"
            slabel = f"{rel}  [{tag}]"
            presets[slabel] = jpath
            seen_paths.add(os.path.normcase(os.path.abspath(jpath)))
    return presets


def apply_sidecar_selection(dump, selection, presets=None):
    """Apply a GUI sidecar selector choice ('Auto...', 'None...', preset label, or path)."""
    sel = (selection or "").strip()
    if not sel or sel == SIDECAR_AUTO:
        set_override(dump, None)
    elif sel == SIDECAR_NONE:
        set_override(dump, False)
    elif presets and sel in presets:
        set_override(dump, presets[sel])
    elif os.path.isfile(sel):
        set_override(dump, sel)
    else:
        set_override(dump, None)


def sha1_of(path):
    hashes = _image_hashes(path)
    if hashes is None:
        raise OSError(f"could not read image {path!r}")
    return hashes[0]


def sha256_of(path):
    hashes = _image_hashes(path)
    if hashes is None:
        raise OSError(f"could not read image {path!r}")
    return hashes[1]


def problems(path, data, image_bytes=None):
    """What is wrong with an image's sidecar: a list of messages (empty = fine).
    The facts that can be checked against the file are size, SHA-1/SHA-256
    when given, and its name (a different name is fine only when the bytes
    match the declared fingerprint). The rest is the schema."""
    out = []
    if data is None:
        return [f"{os.path.relpath(path, DUMPS_DIR)}: no sidecar ({os.path.basename(path)}.json)"]
    rel = os.path.relpath(path, DUMPS_DIR)
    for key, fields in SCHEMA.items():
        if key not in data:
            out.append(f"{rel}: no \"{key}\"")
        elif fields:
            missing = [f for f in fields if f not in data[key]]
            if missing:
                out.append(f"{rel}: \"{key}\" lacks {', '.join(missing)}")
    extra = set(data) - set(SCHEMA)
    if extra:
        out.append(f"{rel}: unknown keys {sorted(extra)}")
    image = data.get("image") or {}
    actual_size = len(image_bytes) if image_bytes is not None else os.path.getsize(path)
    actual_sha1 = None
    actual_sha256 = None
    if image_bytes is not None:
        actual_sha1 = hashlib.sha1(image_bytes).hexdigest()
        actual_sha256 = hashlib.sha256(image_bytes).hexdigest()
    elif image.get("sha1") or image.get("sha256"):
        actual_sha1, actual_sha256 = _image_hashes(path)
    if image.get("size") != actual_size:
        out.append(f"{rel}: size {image.get('size')} but the file has {actual_size} bytes")
    if image.get("sha1") and image["sha1"].lower() != actual_sha1:
        out.append(f"{rel}: SHA-1 {image['sha1']} but the file's is {actual_sha1}")
    sha256 = image.get("sha256")
    if sha256 is not None:
        if not (isinstance(sha256, str) and len(sha256) == 64
                and all(c in "0123456789abcdefABCDEF" for c in sha256)):
            out.append(f"{rel}: SHA-256 {sha256!r} is not a 64-digit hex fingerprint")
        elif sha256.lower() != actual_sha256:
            out.append(f"{rel}: SHA-256 {sha256} but the file's is {actual_sha256}")
    if data.get("file") != os.path.basename(path):
        same_image = (image.get("size") == actual_size and
                      ((image.get("sha256") and actual_sha256 and image["sha256"].lower() == actual_sha256) or
                       (image.get("sha1") and actual_sha1 and image["sha1"].lower() == actual_sha1)))
        if not same_image:
            out.append(f"{rel}: \"file\" is {data.get('file')!r}")
    source = data.get("source") or {}
    if not source.get("url") and not source.get("note"):
        out.append(f"{rel}: no source URL and no note saying why")
    desc = data.get("desc")
    if not isinstance(desc, list) or not desc or not all(isinstance(p, str) and p.strip() for p in desc):
        out.append(f"{rel}: \"desc\" must be a non-empty list of paragraphs")
    device = data.get("device") or {}
    if not device.get("soc"):
        out.append(f"{rel}: no SoC")
    chip_id = device.get("chipId")
    if chip_id is not None and not (isinstance(chip_id, str) and len(chip_id) == 6 and chip_id.startswith("0x")
                                    and all(c in "0123456789ABCDEFabcdef" for c in chip_id[2:])):
        out.append(f"{rel}: chipId {chip_id!r} is not a \"0x....\" chip ID")
    demod = device.get("demodModel")
    if demod is not None:
        import demods
        if not (isinstance(demod, dict) and demod.get("chip") in demods.MODELS
                and isinstance(demod.get("address"), int) and 0 < demod["address"] < 0x80):
            out.append(f"{rel}: demodModel {demod!r} is not {{\"chip\": one of {sorted(demods.MODELS)}, "
                       f"\"address\": a 7-bit address}}")
    pin = lambda p: isinstance(p, int) and not isinstance(p, bool) and 0 <= p < 192    # noqa: E731
    bus = device.get("gpioI2c")
    if bus is not None and not (isinstance(bus, dict) and set(bus) == {"scl", "sda"} and all(map(pin, bus.values()))):
        out.append(f"{rel}: gpioI2c {bus!r} is not {{\"scl\": a GPIO number, \"sda\": a GPIO number}}")
    pull_ups = device.get("gpioPullUps")
    if pull_ups is not None and not (isinstance(pull_ups, list) and pull_ups and all(map(pin, pull_ups))):
        out.append(f"{rel}: gpioPullUps {pull_ups!r} is not a list of GPIO numbers")
    otp_given = device.get("otp")
    if otp_given is not None:
        try:
            ok = isinstance(otp_given, dict) and bool(otp_given) and all(
                isinstance(k, str) and k.startswith("0x") and int(k, 16) + len(bytes.fromhex(v)) <= 0x400 and v
                for k, v in otp_given.items())
        except (ValueError, AttributeError, TypeError):
            ok = False
        if not ok:
            out.append(f"{rel}: otp is not {{\"0x<offset>\": \"<hex bytes>\"}} within 1 KB")
    key_table = (data.get("simulator") or {}).get("irKeyTable")
    if key_table is not None:
        try:
            ok = isinstance(key_table, dict) and bool(key_table) and all(
                str(int(vkey, 10)) == vkey and 0 <= int(vkey, 10) <= 0xFF and
                0 <= (int(code, 0) if isinstance(code, str) else code) <= 0xFFFF
                for vkey, code in key_table.items())
        except (ValueError, TypeError):
            ok = False
        if not ok:
            out.append(f"{rel}: simulator.irKeyTable must map decimal VKEY strings to 16-bit IR codes")
    return out


def _device(dump):
    return ((load(dump) or {}).get("device")) or {}


def otp(dump):
    """{offset: bytes} of a board's one-time-programmable memory the sidecar
    gives (device.otp), or None."""
    given = _device(dump).get("otp")
    return {int(k, 16): bytes.fromhex(v) for k, v in given.items()} if given else None


def gpio_i2c(dump):
    """(scl, sda) of the I2C bus a board's firmware bit-bangs to its chips
    (device.gpioI2c), or None."""
    given = _device(dump).get("gpioI2c")
    return (given["scl"], given["sda"]) if given else None


def gpio_pull_ups(dump):
    """The GPIO numbers of the input pins a board pulls up (device.gpioPullUps)."""
    return list(_device(dump).get("gpioPullUps") or [])


def demod_model(dump):
    """(chip, 7-bit address) of the demodulator a board's sidecar names
    (device.demodModel), or None."""
    given = _device(dump).get("demodModel")
    return (given["chip"], given["address"]) if given else None


def chip_id(dump):
    """The chip ID a board's sidecar gives (device.chipId), or None."""
    given = _device(dump).get("chipId")
    return int(given, 16) if given else None


def tuner_model(dump):
    """The tuner model dict a board's sidecar gives (device.tunerModel), or None."""
    return _device(dump).get("tunerModel")


def ir_coding(dump):
    """The IR coding string a board's sidecar gives (device.irCoding), or None."""
    return _device(dump).get("irCoding")


def ir_key_table(dump):
    """An image-specific {virtual_key: 16-bit IR code} from simulator.irKeyTable.

    This supplies tables kept in ROM or in firmware-specific layouts that the
    generic RAM scanner cannot discover. The sidecar is selected by exact
    image fingerprint when the filename differs.
    """
    given = ((load(dump) or {}).get("simulator") or {}).get("irKeyTable")
    if not given:
        return None
    try:
        return {int(vkey, 10): (int(code, 0) if isinstance(code, str) else int(code))
                for vkey, code in given.items()}
    except (AttributeError, TypeError, ValueError):
        return None



def ir_key_names(dump):
    """An explicit image-specific {button_name: firmware VKEY} map, or None.

    When supplied, this map is authoritative for symbolic button names. It
    prevents generic VKEY fallbacks from aliasing a shifted firmware key to a
    different button (for example, unshifted YELLOW to shifted RED).
    """
    given = ((load(dump) or {}).get("simulator") or {}).get("irKeyNames")
    if not isinstance(given, dict) or not given:
        return None
    out = {}
    try:
        for name, vkey in given.items():
            name = str(name).strip().upper()
            value = int(vkey)
            if not name or not 0 <= value <= 0xFF:
                return None
            out[name] = value
    except (TypeError, ValueError):
        return None
    return out

"""Partition and compare GuideBot normal-exit regression datasets."""

import argparse
from collections import Counter
import hashlib
import json
from pathlib import Path, PureWindowsPath
import tempfile


ROOT = Path(__file__).resolve().parents[2]
FIXTURES = ROOT / "android/tests/fixtures/guidebot_routing"
REGISTRY = FIXTURES / "exclusions.json"


def read(path):
    return json.loads(path.read_bytes())


def digest(path):
    result = hashlib.sha256()
    with path.open("rb") as stream:
        for chunk in iter(lambda: stream.read(1024 * 1024), b""):
            result.update(chunk)
    return result.hexdigest()


def level_key(target, descriptor, ordinal, member):
    return (target, descriptor.casefold(), ordinal, member.casefold())


def exclusions_for(edition):
    rows = {}
    for level in edition["levels"]:
        key = level_key(level["target_index"], level["descriptor"], level["ordinal"], level["member"])
        if key in rows:
            raise ValueError(f"Duplicate exclusion in {edition['archive']}: {key}")
        rows[key] = level["reason"]
    return rows


def checkout_exclusions(repo):
    """Use the reviewed levels belonging to this checkout, including older trees without a registry"""
    registry = repo / REGISTRY.relative_to(ROOT)
    if not registry.is_file():
        return {}
    return metadata_exclusions(repo / "game_data/mission_files", registry)


def metadata_exclusions(root, registry=REGISTRY, selected=None):
    """Resolve checked-in regression inputs, including a checkout without private archives."""
    wanted = None if selected is None else {Path(p).as_posix().casefold() for p in selected}
    matches = {}
    for edition in read(registry)["editions"]:
        archive = root / edition["archive"]
        metadata = archive.with_suffix(".json")
        key = metadata.relative_to(root).as_posix().casefold()
        if wanted is not None and key not in wanted:
            continue
        if not metadata.is_file():
            continue
        # Follow the runner's archive order. Metadata can stand in only for an absent archive
        owner = next((f for ext in (".zip", ".7z", ".rar") if (f := archive.with_suffix(ext)).is_file()), None)
        if owner is not None:
            if digest(owner) != edition["archive_sha256"]:
                continue
        else:
            content = metadata.read_bytes().replace(b"\r\n", b"\n")
            if hashlib.sha256(content).hexdigest() != edition.get("metadata_sha256"):
                continue
        if key in matches:
            raise ValueError(f"Duplicate metadata edition: {key}")
        matches[key] = exclusions_for(edition)
    return matches


def level_rows(missions):
    for mission in missions if isinstance(missions, list) else [missions]:
        for level in mission["levels"]:
            yield (
                level_key(
                    mission.get("target_index", 0), mission["mission_filename"], level["level_num"], level["level_file"]
                ),
                level,
            )


def route_record(name, key, level):
    steps = level.get("route_steps", [])
    prefix = next((i for i, step in enumerate(steps) if step.get("calculated") is False), len(steps))
    analyzed = level.get("status", "ok") == "ok"
    complete = bool(
        analyzed and level["route_status"] == "ok" and steps and steps[-1]["kind"] == "exit" and prefix == len(steps)
    )
    # Match the original ordered-step comparison, including both key masks and diagnostics
    state = [
        level.get("status", "ok"),
        level["route_status"],
        level.get("route_problem"),
        level.get("route_required_key_mask"),
        level.get("route_completing_key_mask_set"),
        steps,
    ]
    signature = hashlib.sha256(json.dumps(state, sort_keys=True, separators=(",", ":")).encode()).hexdigest()
    target, descriptor, ordinal, member = key
    record = dict(
        archive=name,
        target_index=target,
        descriptor=descriptor,
        ordinal=ordinal,
        member=member,
        analyzed=analyzed,
        complete=complete,
        calculated_prefix=prefix,
        route_sha256=signature,
    )
    if not complete and level.get("route_problem"):
        record["diagnostic"] = level["route_problem"]
    return record


def catalog(root, registry=REGISTRY):
    editions = {}
    for edition in read(registry)["editions"]:
        name = Path(edition["archive"]).name.casefold()
        if name in editions:
            raise ValueError(f"Duplicate archive name in routing registry: {name}")
        editions[name] = edition
    active, excluded, pins = {}, {}, {}

    def collect(name, fingerprint, rows, reviewed):
        if name in pins:
            raise ValueError(f"Duplicate archive: {name}")
        pins[name] = fingerprint
        rejects = exclusions_for(editions[name]) if reviewed else {}
        for key, level in rows:
            identity = (name, *key)
            if identity in active or identity in excluded:
                raise ValueError(f"Duplicate catalog level: {identity}")
            record = route_record(name, key, level)
            if key in rejects:
                excluded[identity] = dict(record, reason=rejects[key])
            else:
                active[identity] = record
        # An absent raw row must not silently shrink a reviewed edition.
        missing = [key for key in rejects if (name, *key) not in excluded]
        if missing:
            raise ValueError(f"Reviewed levels disappeared from {name}: {missing}")

    for phase in ("levelpack", "other"):
        folder = root / f"catalog-qualification-{phase}"
        for archive in read(folder / "summary.json"):
            name = archive["name"].casefold()
            fingerprint = digest(Path(archive["zip"]))
            reviewed = name in editions and fingerprint == editions[name]["archive_sha256"]
            if archive["status"] == "skipped_no_descriptor":
                collect(name, fingerprint, (), reviewed)
                continue
            if archive["status"] != "passed":
                raise ValueError(f"Unfinished catalog input: {name} ({archive['status']})")
            metadata = folder / "metadata" / PureWindowsPath(archive["metadata_json"]).name
            collect(name, fingerprint, level_rows(read(metadata)), reviewed)

    # Pumo is delivered as individually staged requests. Verify the resources which were actually issued.
    name = "pmines_v11.7z"
    requests = [json.loads(s) for s in (root / "pumo/requests.jsonl").read_bytes().splitlines()]
    receipts = read(root / "pumo/result.json")["receipts"]
    if len(requests) != 14 or [r["request_id"] for r in requests] != [r["request_id"] for r in receipts]:
        raise ValueError("The 14 separate Pumo requests and receipts do not match")
    owners = set()
    rows = []
    for request, receipt in zip(requests, receipts):
        (hog,) = (Path(p) for p in request["hog_paths"] if Path(p).name.casefold() == "pmines.hog")
        owners.add((hog, hog.with_name(request["mission_filename"])))
        ((key, level),) = level_rows(receipt)
        # Target zero is implicit in these single original requests.
        if (key[1], key[2], key[3]) != (
            request["mission_filename"].casefold(),
            request["level_num"],
            request["level_file"].casefold(),
        ):
            raise ValueError(f"Pumo receipt differs from request: {request['request_id']}")
        rows.append((key, level))
    ((hog, descriptor),) = owners
    owner_pin, descriptor_pin = digest(hog), digest(descriptor)
    edition = editions[name]
    collect(
        name,
        owner_pin + "/" + descriptor_pin,
        rows,
        (owner_pin, descriptor_pin) == (edition["owner_hog_sha256"], edition["descriptor_sha256"]),
    )
    return active, excluded, pins


def counts(rows):
    return dict(
        eligible=len(rows),
        analyzed=sum(r["analyzed"] for r in rows),
        complete=sum(r["complete"] for r in rows),
        outstanding=sum(not r["complete"] for r in rows),
    )


def read_rows(path):
    rows = {}
    for line in path.read_bytes().splitlines():
        row = json.loads(line)
        key = (row["archive"], *level_key(row["target_index"], row["descriptor"], row["ordinal"], row["member"]))
        if key in rows:
            raise ValueError(f"Duplicate baseline row: {key}")
        rows[key] = row
    return rows


def compare(before, after):
    if before.keys() != after.keys():
        raise ValueError("Eligible identities changed. Review the dataset change before comparing routing gains.")
    return {
        "gains": [k for k, row in after.items() if row["complete"] and not before[k]["complete"]],
        "losses": [k for k, row in after.items() if not row["complete"] and before[k]["complete"]],
        "shorter_partial_prefixes": [
            k
            for k, row in after.items()
            if not row["complete"]
            and not before[k]["complete"]
            and row["calculated_prefix"] < before[k]["calculated_prefix"]
        ],
        "changed": [k for k, row in after.items() if row != before[k]],
    }


def write_dataset(destination, active, excluded, summary):
    if destination.exists():
        raise FileExistsError(destination)
    destination.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=destination.parent) as temporary:
        stage = Path(temporary) / "dataset"
        stage.mkdir()
        for name, rows in (("eligible", active), ("excluded", excluded)):
            with (stage / (name + ".jsonl")).open("w", encoding="ascii", newline="\n") as out:
                for key in sorted(rows):
                    out.write(json.dumps(rows[key], separators=(",", ":")) + "\n")
        (stage / "summary.json").write_text(json.dumps(summary, indent=2) + "\n", encoding="ascii", newline="\n")
        stage.rename(destination)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    commands = parser.add_subparsers(dest="command", required=True)
    lookup = commands.add_parser("metadata-exclusions", help="Print exact exclusions for a simulation metadata root")
    lookup.add_argument("root", type=Path)
    lookup.add_argument("metadata", nargs="*", help="Restrict archive checks to these relative metadata paths")
    scan = commands.add_parser("catalog", help="Score a frozen-layout catalog or compare it with a scored baseline")
    scan.add_argument("root", type=Path)
    scan.add_argument("--baseline", type=Path, help="Directory containing eligible.jsonl and summary.json")
    scan.add_argument("--xl-census", type=Path, help="Reviewed XL membership when creating a new baseline")
    scan.add_argument("--output", type=Path, help="New directory for eligible and excluded datasets and summary")
    args = parser.parse_args()
    if args.command == "metadata-exclusions":
        print(
            json.dumps(
                {
                    "|".join(map(str, (path, *key))): reason
                    for path, levels in metadata_exclusions(args.root, selected=args.metadata or None).items()
                    for key, reason in levels.items()
                }
            )
        )
        return
    active, excluded, pins = catalog(args.root)
    totals = counts(active.values())
    reasons = dict(sorted(Counter(r["reason"] for r in excluded.values()).items()))
    summary = dict(routing=totals, exclusions=reasons, editions=dict(sorted(pins.items())))
    xl = set()
    if args.baseline:
        previous = read(args.baseline / "summary.json")
        if previous["editions"] != summary["editions"]:
            raise ValueError("The two catalogs used different original editions")
        before = read_rows(args.baseline / "eligible.jsonl")
        before_excluded = read_rows(args.baseline / "excluded.jsonl")
        if {k: r["reason"] for k, r in before_excluded.items()} != {k: r["reason"] for k, r in excluded.items()}:
            raise ValueError("Reviewed exclusions changed. Rebuild both datasets before scoring gains.")
        xl = {k for part in (before, before_excluded) for k, r in part.items() if r.get("xl")}
    if args.xl_census:
        reviewed = {
            (r["archive"].casefold(), *level_key(r.get("target_index", 0), r["mission"], r["ordinal"], r["member"]))
            for r in read(args.xl_census)["catalog_details"]
        }
        if not reviewed or (args.baseline and xl != reviewed):
            raise ValueError("XL membership differs from the reference")
        xl = reviewed
    if xl:
        for key in xl:
            row = active[key] if key in active else excluded[key]
            row["xl"] = True
        summary["xl_routing"] = counts([r for r in active.values() if r.get("xl")])
    if args.baseline:
        summary["comparison"] = compare(before, active)
    if args.output:
        write_dataset(args.output, active, excluded, summary)
    print(json.dumps({k: v for k, v in summary.items() if k != "editions"}, indent=2))


if __name__ == "__main__":
    main()

"""Run authored starts against exact XL mission owners with ordinary flight input."""

import argparse
import json
from pathlib import Path
import re
import shutil
import subprocess
import time

from input_demo_assets import AssetError, _hog_member
from nightly_corpus_stage import member_path, reject_links
from xl_readiness import digest, extraction_identity, levels, stage_case, verify_resources, write


MINIMUM_FREE = 4 * 1024**3
FLIGHT_SCHEMA = "dxx-guidebot-route-confirmation-v1"
SWITCH_EXPECTATIONS = (
    ("expected_guided_switches", "guided_switch_expectation_met", True),
    ("expected_switches", "switch_expectation_met", False),
)


def read_json(path):
    return json.loads(path.read_text(encoding="utf-8-sig"))


def check_hash(path, expected, label):
    reject_links(path)
    if not path.is_file() or digest(path) != expected:
        raise ValueError(f"{label} identity mismatch: {path}")


def unique_file(directory, filename):
    matches = [path for path in directory.iterdir() if path.name.casefold() == filename.casefold() and path.is_file()]
    if len(matches) != 1:
        raise ValueError(f"Missing or ambiguous owner file: {filename}")
    return matches[0]


def owned_member(missions, owner, name):
    if owner.suffix.lower() == ".hog":
        member = _hog_member(owner, (name,))
        if member is None:
            raise ValueError(f"Member absent from the selected owner HOG: {name}")
        # A loose duplicate can change which bytes the engine opens.
        loose = [p for p in missions.iterdir() if p.name.casefold() == name.casefold() and p.is_file()]
        if any(digest(p) != member[2] for p in loose):
            raise ValueError(f"Loose member competes with the selected owner HOG: {name}")
        return member[2]
    if owner.name.casefold() != name.casefold():
        raise ValueError(f"Loose owner does not advertise these member bytes: {name}")
    return digest(owner)


def stage_and_check(args, case, archive, area, stages):
    descriptor = member_path(case["descriptor"])
    mission = descriptor.stem.casefold()
    candidate = case["container"]
    owner_name = member_path(candidate["path"])
    if owner_name.parent != descriptor.parent:
        raise ValueError("Mission container must be owned by the selected descriptor directory")
    expected_hog = descriptor.with_suffix(".hog").name.casefold()
    if owner_name.suffix.lower() == ".hog" and owner_name.name.casefold() != expected_hog:
        raise ValueError("Mission HOG must be the sibling selected by the descriptor")
    key = (archive["sha256"], case["descriptor"], case["descriptor_sha256"], args.resource_profile)
    if key not in stages:
        directory = area / "stages" / str(len(stages))
        directory.mkdir(parents=True)
        if archive.get("staged"):
            # The issuer records the source archive and the normalized stage independently.
            staged = args.assets / member_path(archive["staged"])
            check_hash(staged / "identity.json", archive["stage_identity_sha256"], "Stage manifest")
            identity = read_json(staged / "identity.json")
            extra = staged / "extra"
            if identity != {"archive_sha256": archive["sha256"], "entries": extraction_identity(extra)}:
                raise ValueError("Verified stage payload differs from its manifest")
            check_hash(args.assets / member_path(archive["path"]), archive["sha256"], "Source archive")
        else:
            spec = dict(case, level=case["ordinal"], level_file=case["member"].casefold())
            cache = area / "extract"
            cache.mkdir(exist_ok=True)
            extra = stage_case(args.assets, archive, spec, directory, args.seven_zip, cache)
        stages[key] = extra
    missions = stages[key] / "missions"
    installed_descriptor = unique_file(missions, descriptor.name)
    check_hash(installed_descriptor, case["descriptor_sha256"], "Descriptor")
    advertised = {row["level"]: row["level_file"] for row in levels(installed_descriptor)}
    if advertised.get(case["ordinal"]) != case["member"].casefold():
        raise ValueError("Descriptor does not assign the expected member to the signed ordinal")
    owner = unique_file(missions, owner_name.name)
    if owner.suffix.lower() != ".hog" and any(path.name.casefold() == expected_hog for path in missions.iterdir()):
        raise ValueError("The descriptor selects a mission HOG before the asserted loose owner")
    check_hash(owner, candidate["sha256"], "Owner container")
    if owned_member(missions, owner, case["member"]) != case["member_sha256"]:
        raise ValueError("Selected owner member identity mismatch")

    # Sequential exits use the descriptor. A known native branch can explicitly
    # request another ordinal, which the engine must match at the actual exit.
    destination = case.get("destination", case["ordinal"] + 1)
    if case["ordinal"] <= 0 and "destination" not in case:
        raise ValueError("Secret starts require an explicitly attributable destination")
    if type(destination) is not int or destination == 0:
        raise ValueError("The native destination must be a nonzero signed ordinal")
    if destination in advertised:
        name = advertised[destination]
        target = {"kind": "member", "ordinal": destination, "file": name, "sha256": owned_member(missions, owner, name)}
    elif destination == max(advertised) + 1:
        target = {"kind": "ending", "ordinal": destination}
    else:
        raise ValueError("Destination is neither an advertised member nor the descriptor ending")
    return stages[key], mission, target


def matches_member(actual, filename, checksum):
    return (
        actual.get("file", "").replace("\\", "/").casefold() in {filename.casefold(), "missions/" + filename.casefold()}
        and actual.get("sha256") == checksum
    )


def inspect_receipt(receipt, case, mission, target, zero):
    method = receipt.get("method", {})
    if (
        receipt.get("schema") != FLIGHT_SCHEMA
        or receipt.get("mission", "").casefold() != mission
        or receipt.get("level") != case["ordinal"]
        or (receipt.get("seed"), receipt.get("fixed_hz"), receipt.get("difficulty")) != (1, 60, 0)
        or method.get("actor") != "player"
        or method.get("execution") != "ordinary_input"
        or method.get("zero_thrust") is not zero
        or method.get("assists") != []
    ):
        return "invalid flight contract"
    start_kind = "native_new_game" if case["ordinal"] == 1 else "direct_level_start"
    if receipt.get("start_state", {}).get("kind") != start_kind or not matches_member(
        receipt.get("start_member", {}), case["member"], case["member_sha256"]
    ):
        return "unexpected authored start or member"
    transition = receipt.get("native_transition")
    ending = receipt.get("mission_completion")
    if transition or ending:
        goal = receipt.get("verification_goal", {})
        if goal.get("requested_ordinal") != target["ordinal"]:
            return "wrong requested destination"
        if transition and target["kind"] == "member":
            valid = (
                transition.get("from_level") == case["ordinal"]
                and transition.get("to_level") == target["ordinal"]
                and matches_member(transition.get("arrival_member", {}), target["file"], target["sha256"])
                and transition.get("selected_side_contact_frame", 0) > 0
                and receipt.get("last_actor_state", {}).get("controllable") is True
            )
        elif ending and target["kind"] == "ending":
            valid = (
                ending.get("from_level") == case["ordinal"]
                and ending.get("terminal_ordinal") == target["ordinal"]
                and ending.get("pilot_alive") is True
                and ending.get("native_commit_frame", 0) > 0
                and ending.get("selected_side_contact_frame", 0) > 0
            )
        else:
            valid = False
        if not valid:
            return "wrong native destination or missing contact"
        if receipt.get("status") == "confirmed":
            return "zero-input arrival" if zero else "independent flight complete"
    return receipt.get("problem") or receipt.get("status") or "incomplete receipt"


def matches_switches(receipt, expected, zero, guided):
    switches = [
        event
        for event in (receipt.get("prerequisites") or [])
        if event.get("kind") == "shoot_switch" and bool(event.get("guided_wall_effects")) == guided
    ]
    if zero:
        return not switches and receipt.get("frames", 0) > 0 and receipt.get("status") in {"failed", "timeout"}
    if len(switches) < len(expected):
        return False
    advice = receipt.get("guidebot_advice", [])
    return all(
        all(event.get(field) == value for field, value in witness.items())
        and event.get("operating_shot", {}).get("frame", 0) == event["activation_frame"] > 0
        and (not guided or event["operating_shot"]["weapon"] == 37)
        and any(
            item.get("step", {}).get("trigger") == event["trigger"]
            and item.get("step", {}).get("segment") == event["source_segment"]
            and item.get("step", {}).get("side") == event["source_side"]
            and item.get("executor", {}).get("agrees")
            and item.get("executor", {}).get("selected_from_advice")
            for item in advice
        )
        for event, witness in zip(switches[: len(expected)], expected, strict=True)
    )


def matches_transport_followup(receipt, expected, zero):
    teleport = receipt.get("native_teleport") or {}
    pickups = [event for event in (receipt.get("prerequisites") or []) if event.get("kind") == "pickup"]
    if zero:
        return not teleport.get("count") and not pickups and receipt.get("frames", 0) > 0
    if any(teleport.get(key) != value for key, value in expected["teleport"].items()):
        return False
    pickup = next(
        (
            event
            for event in pickups
            if all(event.get(key) == value for key, value in expected["pickup"].items())
            and all(event.get("native_pickup", {}).get(key) == value for key, value in expected["inventory"].items())
        ),
        None,
    )
    if not pickup or pickup["effect_frame"] <= teleport["frame"]:
        return False
    return any(
        item.get("status") == "ready"
        and item.get("frame") == teleport["frame"]
        and item.get("pilot_segment") == teleport["arrival_segment"]
        and all(item.get("step", {}).get(key) == value for key, value in expected["step"].items())
        and item.get("executor", {}).get("selected_from_advice")
        and item.get("executor", {}).get("object") == pickup["object"]
        and item.get("executor", {}).get("segment") == pickup["source_segment"]
        for item in receipt.get("guidebot_advice", [])
    )


def run_flight(args, case, extra, mission, target, area, engine_sha256):
    user = area / "user"
    user.mkdir()
    result = area / "result.json"
    command = [
        str(args.engine),
        "-nosound",
        "-nomusic",
        "-mission",
        mission,
        "-level",
        str(case["ordinal"]),
        "-hogdir",
        str(args.data),
        "-extra-dir",
        str(extra),
        "-route-confirm-user-dir",
        str(user),
        "-route-confirm-json-out",
        str(result),
        "-route-confirm-player-flight",
        "-route-confirm-flight-difficulty",
        "0",
        "-route-confirm-timeout-seconds",
        str(args.seconds),
        "-route-confirm-destination",
        str(target["ordinal"]),
    ]
    if args.observe_combat:
        command.append("-route-confirm-observe-combat")
    if args.observe_advice:
        command.append(
            "-route-confirm-observe-progression"
            if args.advice_request == "progression"
            else "-route-confirm-observe-advice"
        )
    if args.windowed:
        command.append("-window")
    else:
        command.extend(("-route-confirm-load-proof", str(area / "load.json")))
    if args.zero:
        command.append("-route-confirm-zero-thrust")
    write(area / "argv.json", command)
    if shutil.disk_usage(area).free < MINIMUM_FREE:
        raise OSError("Flight output requires 4 GiB free")
    started = time.monotonic()
    code = None
    problem = None
    with (area / "engine.log").open("xb") as log:
        try:
            code = subprocess.run(
                command, cwd=area, stdout=log, stderr=subprocess.STDOUT, timeout=args.wall_timeout, check=False
            ).returncode
        except subprocess.TimeoutExpired:
            problem = "wall timeout"
    outcome = dict(
        case=case,
        target=target,
        engine_sha256=engine_sha256,
        exit=code,
        backend="windowed" if args.windowed else "headless",
        zero_input=args.zero,
        wall_seconds=round(time.monotonic() - started, 3),
    )
    if result.is_file():
        receipt = read_json(result)
        outcome.update(
            result_sha256=digest(result),
            observed_start=receipt.get("start_member"),
            frame=receipt.get("frames"),
            outcome=problem or inspect_receipt(receipt, case, mission, target, args.zero),
        )
        authentic_flight = not problem and outcome["outcome"] not in {
            "invalid flight contract",
            "unexpected authored start or member",
        }
        if args.observe_combat and authentic_flight:
            if isinstance(receipt.get("combat"), dict):
                outcome["combat"] = receipt["combat"]
            else:
                outcome["outcome"] = "engine produced no requested combat observation"
                authentic_flight = False
        for expectation, check, guided in SWITCH_EXPECTATIONS:
            if expected := case.get(expectation):
                outcome[check] = authentic_flight and matches_switches(receipt, expected, args.zero, guided)
        if expected := case.get("expected_transport_followup"):
            outcome["transport_followup_expectation_met"] = authentic_flight and matches_transport_followup(
                receipt, expected, args.zero
            )
    else:
        outcome["outcome"] = problem or "engine produced no flight receipt"
    return outcome


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for argument in ("manifest", "assets", "data", "engine", "output"):
        parser.add_argument("--" + argument, type=Path, required=True)
    parser.add_argument("--seven-zip", type=Path)
    parser.add_argument("--resource-profile", choices=("authentic-vertigo-xl-v1",), default="authentic-vertigo-xl-v1")
    parser.add_argument("--seconds", type=int, default=90)
    parser.add_argument("--wall-timeout", type=int, default=120)
    parser.add_argument("--case", action="append", help="Run only these case IDs")
    parser.add_argument("--windowed", action="store_true")
    parser.add_argument("--observe-advice", action="store_true")
    parser.add_argument(
        "--observe-combat",
        action="store_true",
        help="Record player projectile launches, hits, damage and kills against robots.",
    )
    parser.add_argument("--advice-request", choices=("exit", "progression"), default="exit")
    parser.add_argument("--zero", action="store_true")
    args = parser.parse_args()
    if args.seconds <= 0 or args.wall_timeout <= 0:
        parser.error("Simulation and watchdog limits must be positive")
    for argument in ("assets", "data", "engine", "output"):
        setattr(args, argument, getattr(args, argument).resolve())
    if args.seven_zip:
        args.seven_zip = args.seven_zip.resolve(strict=True)
    manifest = read_json(args.manifest)
    if manifest["schema"] != "dxx-xl-guidebot-flights-v1":
        parser.error("Unsupported flight manifest schema")
    archives = manifest["archives"]
    cases = manifest["cases"]
    identifiers = [case["id"] for case in cases]
    if (
        not cases
        or len(set(identifiers)) != len(cases)
        or any(not re.fullmatch(r"[a-zA-Z0-9][a-zA-Z0-9_-]{0,63}", name) for name in identifiers)
        or (args.case and not set(args.case).issubset(identifiers))
    ):
        parser.error("Invalid or missing flight case IDs")
    resources = verify_resources(args.data)
    engine_sha256 = digest(args.engine)
    args.output.mkdir(parents=True, exist_ok=False)
    stages = {}
    expectation_failed = False
    for case in cases:
        if args.case and case["id"] not in args.case:
            continue
        area = args.output / case["id"]
        area.mkdir()
        try:
            extra, mission, target = stage_and_check(args, case, archives[case["archive"]], args.output, stages)
            outcome = run_flight(args, case, extra, mission, target, area, engine_sha256)
        except (AssetError, OSError, ValueError) as error:
            outcome = {"case": case, "outcome": "case rejected", "reason": str(error)}
        write(area / "run.json", outcome)
        print(case["id"], outcome["outcome"], outcome.get("reason", ""), flush=True)
        for expectation, check, _ in SWITCH_EXPECTATIONS:
            if case.get(expectation) and not outcome.get(check):
                print(case["id"], expectation, "did not match the observed effects", flush=True)
                expectation_failed = True
        if case.get("expected_transport_followup") and not outcome.get("transport_followup_expectation_met"):
            print(case["id"], "transport follow-up did not match the observed effects", flush=True)
            expectation_failed = True
    if verify_resources(args.data) != resources or digest(args.engine) != engine_sha256:
        raise ValueError("Engine or runtime resources changed during the batch")
    if expectation_failed:
        raise SystemExit(1)


if __name__ == "__main__":
    main()

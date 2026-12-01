"""Test the owner and destination checks without retail data."""

import hashlib
from pathlib import Path
import struct
import tempfile
from types import SimpleNamespace
import unittest
from zipfile import ZipFile

from xl_guidebot_flights import inspect_receipt, stage_and_check


def sha(data):
    return hashlib.sha256(data).hexdigest()


class GuidebotFlightContract(unittest.TestCase):
    def test_same_named_member_from_different_owner_is_rejected(self):
        descriptor = b"name = Original\ntype = normal\nnum_levels = 1\nfirst.rl2\nnum_secrets = 1\nsecret.rl2,1\n"
        member = b"first edition level bytes"
        secret = b"the original secret level bytes"
        hog = b"DHF" + struct.pack("<13si", b"first.rl2", len(member)) + member
        hog += struct.pack("<13si", b"secret.rl2", len(secret)) + secret
        with tempfile.TemporaryDirectory() as folder:
            root = Path(folder)
            archive = root / "original.zip"
            with ZipFile(archive, "w") as package:
                package.writestr("missions/original.mn2", descriptor)
                package.writestr("missions/original.hog", hog)
            source = dict(path=archive.name, size=archive.stat().st_size, sha256=sha(archive.read_bytes()))
            case = dict(
                ordinal=1,
                member="first.rl2",
                member_sha256=sha(member),
                descriptor="missions/original.mn2",
                descriptor_sha256=sha(descriptor),
                container=dict(path="missions/original.hog", sha256=sha(hog)),
            )
            args = SimpleNamespace(assets=root, resource_profile="authentic-vertigo-xl-v1", seven_zip=None)
            stages = {}
            _, mission, destination = stage_and_check(args, case, source, root, stages)
            self.assertEqual(mission, "original")
            self.assertEqual(destination, {"kind": "ending", "ordinal": 2})
            _, _, destination = stage_and_check(args, dict(case, destination=-1), source, root, stages)
            self.assertEqual(
                destination, {"kind": "member", "ordinal": -1, "file": "secret.rl2", "sha256": sha(secret)}
            )
            with self.assertRaisesRegex(
                ValueError, "Destination is neither an advertised member nor the descriptor ending"
            ):
                stage_and_check(args, dict(case, destination=-2), source, root, stages)
            case["member_sha256"] = sha(b"different edition of first.rl2")
            with self.assertRaisesRegex(ValueError, "Selected owner member identity mismatch"):
                stage_and_check(args, case, source, root, stages)

    def test_sibling_arrival_does_not_satisfy_requested_branch(self):
        case = {"ordinal": 3, "member": "first.rl2", "member_sha256": "first"}
        target = {"ordinal": 5, "kind": "member", "file": "branch.rl2", "sha256": "branch"}
        receipt = {
            "schema": "dxx-guidebot-route-confirmation-v1",
            "mission": "original",
            "level": 3,
            "seed": 1,
            "fixed_hz": 60,
            "difficulty": 0,
            "method": {"actor": "player", "execution": "ordinary_input", "zero_thrust": False, "assists": []},
            "start_state": {"kind": "direct_level_start"},
            "start_member": {"file": "first.rl2", "sha256": "first"},
            "status": "confirmed",
            "last_actor_state": {"controllable": True},
            "verification_goal": {"requested_ordinal": 5},
            "native_transition": {
                "from_level": 3,
                "to_level": 5,
                "selected_side_contact_frame": 10,
                "arrival_member": {"file": "branch.rl2", "sha256": "branch"},
            },
        }
        self.assertEqual(inspect_receipt(receipt, case, "original", target, False), "independent flight complete")
        receipt["native_transition"]["to_level"] = 4
        self.assertEqual(
            inspect_receipt(receipt, case, "original", target, False), "wrong native destination or missing contact"
        )
        receipt["native_transition"]["to_level"] = 5
        receipt["native_transition"]["arrival_member"]["sha256"] = "other-owner-same-name"
        self.assertEqual(
            inspect_receipt(receipt, case, "original", target, False), "wrong native destination or missing contact"
        )


if __name__ == "__main__":
    unittest.main()

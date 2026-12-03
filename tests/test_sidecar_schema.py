"""Executable examples for sidecar v1. This is not the application reader (8.2)."""

import copy
import json
import math
from pathlib import Path
import unittest

from jsonschema import Draft202012Validator, ValidationError

ROOT = Path(__file__).resolve().parents[1]
FIXTURES = ROOT / "tests" / "fixtures" / "sidecar"


def require(condition, message):
    if not condition:
        raise ValueError(message)


def unique_items(items, key, label):
    indexed = {key(item): item for item in items}
    require(len(indexed) == len(items), f"duplicate {label}")
    return indexed


def strict_json(text):
    def object_from_pairs(pairs):
        result = dict(pairs)
        require(len(result) == len(pairs), "duplicate JSON key")
        return result

    def finite_float(token):
        value = float(token)
        require(math.isfinite(value), "non-finite JSON number")
        return value

    return json.loads(
        text, object_pairs_hook=object_from_pairs,
        parse_float=finite_float, parse_constant=finite_float,
    )


def read_json(path):
    return strict_json(path.read_text(encoding="utf-8"))


def source_channel_key(row):
    return row["sourceId"], row["sourceChannel"]


def transition_key(row):
    return row["previousEventId"], row["nextEventId"]


def check_regions(project, timeline_ids):
    adjacent = set(zip(timeline_ids, timeline_ids[1:]))
    regions = unique_items(project["editRegions"], transition_key, "edit region")
    for key, region in regions.items():
        require(key in adjacent, "region does not join adjacent live events")
        previous, following, body, join = (
            region[name] for name in ("previousProtected", "nextProtected", "body", "join")
        )
        for interval in (previous, following, body, join):
            require(interval is None or interval["startSample"] < interval["endSample"],
                    "invalid half-open interval")
        if previous is None or following is None:
            require(region["status"] == "missingProtectedZone", "missing protection not marked")
            require(body is None and join is None, "unprotected region has an edit interval")
        elif previous["endSample"] >= following["startSample"]:
            require(region["status"] == "protectedZonesOverlap", "overlap not marked")
            require(body is None and join is None, "overlapping protected zones have an edit interval")
        else:
            require(region["status"] in ("ready", "crossfadeClamped"), "unexpected region status")
            for interval in (body, join):
                if interval is not None:
                    require(previous["endSample"] <= interval["startSample"]
                            and interval["endSample"] <= following["startSample"],
                            "edit interval intersects a protected attack")
            if body is not None and join is not None:
                require(body["endSample"] <= join["startSample"], "body intersects join")
    return regions


def check_semantics(project):
    session = project["session"]
    length = session["lengthSamples"]
    sources = unique_items(project["sources"], lambda row: row["id"], "source ID")
    unique_items(sources.values(), lambda row: row["path"], "source path")
    require(session["nextSourceId"] > max(sources), "source counter would reuse an ID")
    require(length == max(row["lengthSamples"] for row in sources.values()), "wrong session length")
    for source in sources.values():
        require(source["sampleRateHz"] == session["sampleRateHz"], "source rate differs from session")
        parts = source["path"].split("/")
        while parts and parts[0] == "..":
            parts.pop(0)
        require(parts and all(part not in (".", "..") for part in parts), "noncanonical source path")

    def check_source_channel(row):
        source_id, source_channel = source_channel_key(row)
        require(source_id in sources and source_channel < sources[source_id]["channelCount"],
                "unknown source channel")

    channels = project["channels"]
    count = len(channels)
    unique_items(channels, source_channel_key, "channel binding")
    for index, channel in enumerate(channels):
        require(channel["index"] == index, "channels are not in dense index order")
        check_source_channel(channel)
    require({row["sourceId"] for row in channels} == sources.keys(), "unused source")
    require(len(project["delays"]["returnFactors"]) == count, "wrong return factor width")
    require(len(project["render"]["channels"]) == count, "wrong render channel width")

    analysis = project["analysis"]
    if analysis is not None:
        require(analysis["referenceChannel"] < count, "unknown analysis reference")
        require(analysis["fromSample"] + analysis["lengthSamples"] <= length,
                "analysis window exceeds session")

    events = unique_items(project["events"], lambda row: row["id"], "event ID")
    times = [event["timeSamples"] for event in events.values()]
    require(times == sorted(times), "events are not chronological")
    for event in events.values():
        require(event["timeSamples"] < length, "event outside session")
        require(event["referenceChannel"] < count, "unknown event reference")
        require(len(event["energy"]) == count, "wrong energy width")
        observations = unique_items(event["observations"], lambda row: row["channel"], "observation")
        require(all(channel < count for channel in observations), "unknown observation channel")

    unique_items(project["features"], lambda row: (*source_channel_key(row), row["kind"], row["variant"]),
                 "feature key")
    for feature in project["features"]:
        check_source_channel(feature)

    delays = unique_items(project["delays"]["rows"], lambda row: row["eventId"], "delay row")
    for event_id, row in delays.items():
        require(event_id in events, "delay references missing event")
        require(len(row["rawTdoaSamples"]) == count, "wrong TDOA width")

    regions = check_regions(project, list(events))
    decisions = unique_items(project["editDecisions"], transition_key, "edit decision")
    for key, row in decisions.items():
        require(key in regions, "decision has no matching region")
        require(row["comparedChannels"] <= count, "impossible number of measured channels")
        if row["candidate"] == "crossfade":
            require(regions[key]["join"] is not None, "crossfade has no join")
        if row["candidate"] == "wsolaNeeded":
            require(regions[key]["body"] is not None, "WSOLA candidate has no decay body")

    history = project["editLog"]
    sequence = [row["sequence"] for row in history]
    require(sequence == sorted(set(sequence)), "edit sequence is not strictly increasing")
    require(session["nextEditSequence"] > max(sequence, default=0), "edit counter would reuse an ID")
    require(all(row["channel"] is None or row["channel"] < count for row in history),
            "unknown edit channel")
    historical_ids = [row["eventId"] for row in history]
    require(session["nextEventId"] > max([*events, *historical_ids], default=-1),
            "event counter would reuse an ID")


def change(project, path, value):
    project = copy.deepcopy(project)
    target = project
    for key in path[:-1]:
        target = target[key]
    target[path[-1]] = value
    return project


class SidecarSchema(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        schema = read_json(ROOT / "schema" / "sidecar-v1.schema.json")
        Draft202012Validator.check_schema(schema)
        cls.validator = Draft202012Validator(schema)
        cls.minimal = read_json(FIXTURES / "v1-minimal.json")
        cls.edited = read_json(FIXTURES / "v1-edited.json")

    def test_fixtures_match_shape_and_semantics(self):
        for name, project in (("minimal", self.minimal), ("edited", self.edited)):
            with self.subTest(name=name):
                self.validator.validate(project)
                check_semantics(project)
                self.assertEqual(strict_json(json.dumps(project, ensure_ascii=False)), project)

    def test_shape_rejects_invalid_data(self):
        for path, value in (
            (("schemaVersion",), 2),
            (("sources", 0, "fingerprint", "digest"), "deadbeef"),
            (("sources", 0, "sessionOffsetSamples"), 1),
            (("sources", 0, "path"), "/tmp/kit.wav"),
            (("sources", 0, "path"), "C:\\kit.wav"),
            (("sources", 0, "path"), "https://example.org/kit.wav"),
            (("sources", 0, "path"), "stems/kit.wav\n"),
            (("events", 0, "origin"), 0),
            (("events", 0, "id"), -1),
            (("delays", "rows", 0, "rawTdoaSamples"), [None, None]),
            (("render", "mode"), "wsola"),
            (("render", "channels", 0, "mute"), True),
        ):
            with self.subTest(path=path, value=value), self.assertRaises(ValidationError):
                self.validator.validate(change(self.edited, path, value))

    def test_cross_field_rules_reject_valid_shape_but_invalid_session(self):
        for path, value in (
            (("channels", 1, "sourceId"), 999),
            (("channels", 0, "sourceChannel"), 1),
            (("channels", 1, "index"), 0),
            (("sources", 0, "sampleRateHz"), 96000),
            (("sources", 0, "path"), "stems/../kit.wav"),
            (("analysis", "fromSample"), 1),
            (("events", 1, "id"), 3),
            (("events", 0, "timeSamples"), 4200),
            (("events", 1, "timeSamples"), 48000),
            (("delays", "rows", 1, "eventId"), 11),
            (("delays", "rows", 0, "rawTdoaSamples"), [0, 12.5, None]),
            (("editRegions", 0, "join", "endSample"), 4001),
            (("editRegions", 0, "nextEventId"), 11),
            (("editDecisions", 0, "previousEventId"), 8),
            (("session", "nextEventId"), 11),
            (("editLog", 1, "sequence"), 13),
        ):
            with self.subTest(path=path):
                project = change(self.edited, path, value)
                self.validator.validate(project)
                with self.assertRaises(ValueError):
                    check_semantics(project)

    def test_nonstandard_json_is_rejected_before_schema_validation(self):
        for text in ('{"id": 1, "id": 2}', '{"n": NaN}', '{"n": Infinity}', '{"n": 1e999}'):
            with self.subTest(text=text), self.assertRaises(ValueError):
                strict_json(text)

    def test_detect_schema_version(self):
        # v1 fixture should be detected as version 1
        v1_path = FIXTURES / "v1-minimal.json"
        content = v1_path.read_text(encoding="utf-8")
        import re
        match = re.search(r'"schemaVersion"\s*:\s*(\d+)', content)
        self.assertIsNotNone(match)
        self.assertEqual(int(match.group(1)), 1)

        # Unknown format should return 0 (not testable without C++)
        # But we can verify our fixtures have correct format
        self.assertIn("beat-equalizer-project", content)

    def test_schema_version_in_fixtures(self):
        for name in ("v1-minimal.json", "v1-edited.json"):
            with self.subTest(name=name):
                project = read_json(FIXTURES / name)
                self.assertEqual(project.get("schemaVersion"), 1)
                self.assertEqual(project.get("format"), "beat-equalizer-project")


if __name__ == "__main__":
    unittest.main()

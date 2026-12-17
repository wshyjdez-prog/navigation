"""G8 client example and HTTP acceptance check. Uses the running service only."""
import argparse
import json
import os
from pathlib import Path
import time
from urllib.error import HTTPError
from urllib.request import Request, urlopen

PREFIX = "/api/v1/navigation/sessions"
FUSION_PREFIX = "/api/v1/fusion/sessions"
DETOUR_DESTINATION = {"coordinate": [113.87934695794839, 22.55514558407136],
                      "edge_id": 29424, "offset_m": 150.0}


class Client:
    def __init__(self, url):
        self.url = url.rstrip("/")
        self.token = os.getenv("G6_SERVICE_TOKEN")

    def call(self, path, body=None, expected=200):
        headers = {"Content-Type": "application/json"} if body is not None else {}
        if self.token:
            headers["Authorization"] = "Bearer " + self.token
        data = None if body is None else json.dumps(body).encode("utf-8")
        try:
            with urlopen(Request(self.url+path, data=data, headers=headers), timeout=8) as response:
                status, result = response.status, json.load(response)
        except HTTPError as exc:
            with exc:
                status, result = exc.code, json.load(exc)
        assert status == expected, (path, status, expected, result)
        return result

    def wait(self, path, condition, timeout=30):
        until = time.monotonic()+timeout
        while time.monotonic() < until:
            snapshot = self.call(path+"/snapshot")
            if condition(snapshot):
                return snapshot
            if snapshot["lifecycle"] == "failed":
                raise AssertionError(snapshot["message"])
            time.sleep(.2)
        raise AssertionError("Timed out waiting for " + path)


def verify(client, examples_dir=None, *, expect_new_g4=False):
    health = client.call("/api/v1/health")
    assert health["api_version"] == "v1" and "route_0_5m" in health["replay_trajectories"]
    assert client.call(PREFIX, {"network_version": "wrong"}, 400)["error"]["code"] == "ROADNET_MISMATCH"
    if not health["live_source_configured"]:
        assert client.call(PREFIX, {"mode": "live"}, 503)["error"]["code"] == "LIVE_SOURCE_NOT_CONFIGURED"
    ids = []
    try:
        initial = client.call(PREFIX, {"trajectory_id": "route_0_5m", "playback_speed": 20,
                                      "reroute_strategy": "delayed", "destination": DETOUR_DESTINATION}, 201)
        session = PREFIX+"/"+initial["session_id"]
        ids.append(session)
        assert initial["state"] == "calculating" and initial["active_route"] is None
        ready = client.wait(session, lambda s: s["state"] == "navigating")
        source = ready["integration"]
        assert source["deliverable"] and source["kind"] == "g4_http_g5_replay"
        assert source["g4_request_id"] and source["g5_stream_id"]
        assert source["sample_time_base"] == "relative" and not source["physical_live_gps_verified"]
        first_route = ready["active_route"]["route_id"]
        if expect_new_g4:
            assert ready["active_route"]["metadata"]["algorithm_backend"] == "g4_a3_cpp"
        assert ready["guidance"] is not None
        assert client.call(session+"/actions", {"action": "pause"})["state"] == "paused"
        assert client.call(session+"/actions", {"action": "resume"})["state"] == "navigating"
        if expect_new_g4:
            assert client.call(PREFIX, {"route_count": 0}, 400)["error"]["code"] == "INVALID_OPTION"
            multi = client.call(PREFIX, {"trajectory_id": "route_0_5m", "route_count": 4,
                                         "playback_speed": .25}, 201)
            multi_path = PREFIX+"/"+multi["session_id"]
            ids.append(multi_path)
            choices = client.wait(multi_path, lambda s: s["state"] == "navigating")
            assert len(choices["alternative_routes"]) >= 1
            alternate = choices["alternative_routes"][0]
            assert alternate["metadata"]["algorithm_used"] == "astar"
            switched = client.call(multi_path+"/actions", {"action": "switch_route", "route_id": alternate["route_id"]})
            assert switched["active_route"]["route_id"] == alternate["route_id"]
            client.call(multi_path+"/actions", {"action": "stop"})
        other = client.call(PREFIX, {"trajectory_id": "route_0_5m_anomaly"}, 201)
        other_path = PREFIX+"/"+other["session_id"]
        ids.append(other_path)
        assert other_path != session
        assert client.wait(other_path, lambda s: s["state"] == "navigating")["input"]["trajectory_id"] == "route_0_5m_anomaly"
        assert client.call(other_path+"/actions", {"action": "stop"})["lifecycle"] == "stopped"
        pending = client.wait(session, lambda s: s["reroute"]["waiting_confirmation"])
        assert pending["deviation"]["status"] == "confirmed" and pending["active_route"]["route_id"] == first_route
        assert client.call(session+"/actions", {"action": "confirm_reroute", "confirmation_id": "expired"}, 409)["error"]["code"] == "CONFIRMATION_EXPIRED"
        accepted = client.call(session+"/actions", {"action": "confirm_reroute", "confirmation_id": pending["reroute"]["confirmation_id"]})
        assert accepted["state"] == "rerouting"
        replanned = client.wait(session, lambda s: s["state"] == "navigating" and s["active_route"]["route_id"] != first_route)
        assert replanned["destination"] == DETOUR_DESTINATION["coordinate"]
        assert replanned["previous_route"]["route_id"] == first_route
        assert replanned["integration"]["g4_request_id"] != source["g4_request_id"]
        if expect_new_g4:
            assert replanned["active_route"]["metadata"]["algorithm_backend"] == "g4_a3_cpp"
        cursor, events = 0, []
        for _ in range(100):
            page = client.call(session+f"/events?after={cursor}&limit=30")
            events.extend(page["events"])
            cursor = page["next_after"]
            if not page["has_more"]:
                break
        assert [e["sequence"] for e in events] == list(range(1, cursor+1))
        names = {e["event"] for e in events}
        assert {"REPLAN_WAITING", "REPLAN_CONFIRM", "ROUTE_OK", "POSITION"} <= names
        assert client.call(session+"/events?after=999999", expected=409)["error"]["code"] == "EVENT_CURSOR_INVALID"
        stopped = client.call(session+"/actions", {"action": "stop"})
        assert stopped["position"] is None and stopped["active_route"] is None and not stopped["integration"]["deliverable"]
        verified_algorithms = {}
        if expect_new_g4:
            for algorithm in ("dijkstra", "astar", "bidirectional_astar", "ch"):
                initial = client.call(PREFIX, {"algorithm": algorithm, "playback_speed": .25, "route_count": 1}, 201)
                path = PREFIX+"/"+initial["session_id"]
                ids.append(path)
                result = client.wait(path, lambda s: s["state"] == "navigating")
                meta = result["active_route"]["metadata"]
                assert meta["algorithm_backend"] == "g4_a3_cpp" and meta["algorithm_used"] == algorithm
                assert not result["alternative_routes"]
                verified_algorithms[algorithm] = meta["declared_distance_m"]
                client.call(path+"/actions", {"action": "stop"})
            assert max(verified_algorithms.values())-min(verified_algorithms.values()) < 1e-4
        if examples_dir:
            examples_dir.mkdir(parents=True, exist_ok=True)
            examples = {"ready.json": ready, "awaiting_confirmation.json": pending, "replanned.json": replanned,
                        "events.json": [event for event in events if event["event"] in
                                        ("REPLAN_WAITING", "REPLAN_CONFIRM", "ROUTE_OK")]}
            for name, value in examples.items():
                (examples_dir/name).write_text(json.dumps(value, ensure_ascii=False, indent=2)+"\n", encoding="utf-8")
        return {"ok": True, "input": source["kind"], "first_g4_request_id": source["g4_request_id"],
                "replan_g4_request_id": replanned["integration"]["g4_request_id"],
                "confirmation_sample": pending["integration"]["g5_sequence"], "events_read": len(events),
                "g4_algorithm_backend": replanned["active_route"]["metadata"].get("algorithm_backend"),
                "g4_algorithm_distances_m": verified_algorithms,
                "supplier_candidate_switch_checked": expect_new_g4,
                "checks": ["health and input validation", "actual initial G4 planning", "pause and resume",
                           "session isolation", "automatic G6 deviation detection", "expired action guard",
                           "confirmed G4 reroute and fixed destination", "ordered incremental events", "stop invalidation"]}
    finally:
        for session in ids:
            client.call(session+"/actions", {"action": "stop"})


def verify_fusion(client):
    catalog = client.call("/api/v1/fusion/scenes")
    scenes = {item["scene"]: item for item in catalog["scenes"]}
    assert set(scenes) == {"scene_straight", "scene_urban_turn", "scene_junction"}
    assert catalog["schema"] == "g5.fusion.g6.v1" and not catalog["road_binding"]
    assert catalog["source_mode"] == "replay" and catalog["time_base"] == "trajectory_relative_ms"
    assert set(client.call("/api/v1/health")["fusion_scenes"]) == set(scenes)
    sessions = {}
    try:
        for scene, part in scenes.items():
            assert part["n_frames"] == 5050 and part["last_t_ms"] == 504900
            snapshot = client.call(FUSION_PREFIX, {"scene": scene, "playback_speed": 20}, 201)
            assert snapshot["cursor"] == 1 and snapshot["scene"] == scene
            sessions[scene] = FUSION_PREFIX+"/"+snapshot["session_id"]
            assert snapshot["frame"]["is_synthetic"] and snapshot["quality"] == "fused"
        first = sessions[catalog["default_scene"]]
        paused = client.call(first+"/actions", {"action": "pause"})
        time.sleep(.15)
        assert client.call(first+"/snapshot")["cursor"] == paused["cursor"]
        assert client.call(first+"/actions", {"action": "resume"})["state"] == "playing"
        assert client.call(first+"/actions", {"action": "confirm_reroute"}, 400)["error"]["code"] == "INVALID_ACTION"
        assert client.call(PREFIX+"/"+paused["session_id"]+"/snapshot", expected=404)["error"]["code"] == "SESSION_NOT_FOUND"
        evidence = {}
        for scene, path in sessions.items():
            until = time.monotonic()+15
            while time.monotonic() < until:
                snapshot = client.call(path+"/snapshot")
                if snapshot["quality"] == "predicted":
                    break
                time.sleep(.08)
            else:
                raise AssertionError(f"{scene}: no predicted frame received")
            frame = snapshot["frame"]
            assert frame["predicted"] and frame["sigma_m"] >= 0 and "diagnostics" in frame
            assert "edge_id" not in frame and "active_route" not in snapshot
            cursor = 0
            while cursor < snapshot["cursor"]:
                page = client.call(path+f"/events?after={cursor}&limit=200")
                positions = page["events"]
                assert positions and positions[-1]["cursor"] == page["next_after"]
                for index, entry in enumerate(positions, cursor):
                    assert entry["type"] == "fusion_position" and entry["cursor"] == index+1
                    assert entry["frame"]["seq"] == index and entry["frame"]["scene"] == scene
                cursor = page["next_after"]
            evidence[scene] = {"predicted_t_ms": frame["t_ms"], "frames_read": cursor}
        return {"ok": True, "source_mode": catalog["source_mode"], "scenes": evidence}
    finally:
        for path in sessions.values():
            snapshot = client.call(path+"/snapshot")
            if snapshot["state"] in ("playing", "paused"):
                assert client.call(path+"/actions", {"action": "stop"})["state"] == "stopped"


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--url", default="http://127.0.0.1:8060")
    parser.add_argument("--report", type=Path)
    parser.add_argument("--examples-dir", type=Path, help="Save actual response examples from this run")
    parser.add_argument("--verify-fusion", action="store_true", help="Also verify the bundled G5 EKF recordings")
    parser.add_argument("--verify-new-g4", action="store_true", help="Verify the bundled G4 DLL backend and candidate switching")
    args = parser.parse_args()
    client = Client(args.url)
    result = verify(client, args.examples_dir, expect_new_g4=args.verify_new_g4)
    if args.verify_fusion:
        result["fusion"] = verify_fusion(client)
    result = json.dumps(result, ensure_ascii=False, indent=2)
    if args.report:
        args.report.write_text(result+"\n", encoding="utf-8")
    print(result)


if __name__ == "__main__":
    main()

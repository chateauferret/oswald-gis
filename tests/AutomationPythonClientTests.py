import dataclasses
import struct
import sys
import unittest

sys.path.insert(0, "python")

import oswald
from oswald._transport import encode_frame
from oswald.client import InputNamespace, Mapper, SelectionNamespace, Session, _number


class PythonClientTests(unittest.TestCase):
    def test_mapper(self):
        class FakeSession:
            result = 50
            def _require(self, capability):
                self.capability = capability
            def _request(self, method, params):
                self.request = method, params
                return self.result

        session = FakeSession()
        mapper = Session.mapper(session)
        self.assertIsInstance(mapper, Mapper)
        self.assertEqual(session.capability, "mapper.sample")
        with self.assertRaises(oswald.ValidationError):
            mapper.sample(0)
        mapper.add_point(100, -100)
        mapper.add_point(-100, 100, control=(0, 100))
        self.assertEqual(mapper.sample(0), 50.0)
        method, params = session.request
        self.assertEqual(method, "mapper.sample")
        self.assertEqual(params, {"points": [
            {"input": -100., "output": 100., "interpolation": "quadratic", "control": [0., 100.]},
            {"input": 100., "output": -100., "interpolation": "linear", "control": None},
        ], "value": 0.})
        for args in ((True, 1), (float("nan"), 1), (0, float("inf")), (32768, 0), (100, 1)):
            with self.subTest(args=args), self.assertRaises(oswald.ValidationError):
                mapper.add_point(*args)
        for kwargs in ({"control": (0,)}, {"control": (True, 0)},
                       {"control": (0, 0), "interpolation": "square"},
                       {"interpolation": "quadratic"}, {"interpolation": "other"}):
            with self.subTest(kwargs=kwargs), self.assertRaises(oswald.ValidationError):
                mapper.add_point(1, 0, **kwargs)
        for value in (True, float("nan"), float("inf"), 32768):
            with self.subTest(value=value), self.assertRaises(oswald.ValidationError):
                mapper.sample(value)
        for result in (True, None, {}, float("nan"), float("inf"), 32768):
            session.result = result
            with self.subTest(result=result), self.assertRaises(oswald.ConnectionError):
                mapper.sample(0)
        incomplete = Mapper(session)
        incomplete.add_point(0, 0, control=(1, 1))
        with self.assertRaises(oswald.ValidationError):
            incomplete.sample(0)
        incomplete.add_point(0.5, 0)
        with self.assertRaises(oswald.ValidationError):
            incomplete.sample(0)
        bounded = Mapper(session)
        for i in range(256):
            bounded.add_point(i, 0)
        with self.assertRaises(oswald.ValidationError):
            bounded.add_point(256, 0)

    def test_geolocation(self):
        class FakeSession:
            result = {"longitude_deg": -135.0, "latitude_deg": 45.0}
            def _require(self, capability):
                self.capability = capability
            def _request(self, method, params):
                self.request = method, params
                return self.result

        session = FakeSession()
        control = InputNamespace(session)
        self.assertEqual(control.geolocation(), (-135.0, 45.0))
        self.assertEqual(session.capability, "input.geolocation")
        self.assertEqual(session.request, ("input.geolocation", {}))
        for result in (None, {}, {"longitude_deg": True, "latitude_deg": 0},
                       {"longitude_deg": float("nan"), "latitude_deg": 0},
                       {"longitude_deg": 0, "latitude_deg": float("inf")},
                       {"longitude_deg": 181, "latitude_deg": 0},
                       {"longitude_deg": 0, "latitude_deg": -91},
                       {"longitude_deg": 0, "latitude_deg": 0, "extra": 0}):
            session.result = result
            with self.subTest(result=result), self.assertRaises(oswald.ConnectionError):
                control.geolocation()

    def test_additional_inputs(self):
        class FakeSession:
            result = None
            def _require(self, capability):
                self.capability = capability
            def _request(self, method, params):
                self.request = method, params
                return self.result

        session = FakeSession()
        control = InputNamespace(session)
        session.result = 1.25
        self.assertEqual(control.float_slider(-2, 2), 1.25)
        self.assertEqual(session.request, ("input.float_slider",
                                          {"minimum": -2., "maximum": 2., "logarithmic": False}))
        session.result = -2147483648
        for method in (control.integer_slider, control.integer_spin):
            self.assertEqual(method(-2147483648, 2147483647), -2147483648)
            with self.assertRaises(oswald.ValidationError):
                method(True, 10)
            with self.assertRaises(oswald.ValidationError):
                method(0, 2147483648)
        with self.assertRaises(oswald.ValidationError):
            control.float_slider(2, 1)
        with self.assertRaises(oswald.ValidationError):
            control.float_slider(0, 1, logarithmic=1)
        with self.assertRaises(oswald.ValidationError):
            control.integer_slider(0, 1, logarithmic=None)
        for choices in ([], ["A", "A"], ["\0"], ["x" * 16385], [4]):
            with self.subTest(choices=choices), self.assertRaises(oswald.ValidationError):
                control.choice(choices)
        session.result = ["A", "B"]
        self.assertEqual(control.choice(["A", "B"], multiple=True), ["A", "B"])
        session.result = []
        self.assertEqual(control.choice(["A"], multiple=True), [])
        session.result = ["doc:L1"]
        self.assertEqual(control.layers(), ["doc:L1"])
        session.result = ["unknown"]
        with self.assertRaises(oswald.ConnectionError):
            control.choice(["A"])
        session.result = ["A", "B"]
        with self.assertRaises(oswald.ConnectionError):
            control.choice(["A", "B"])
        with self.assertRaises(oswald.ValidationError):
            control.layers(multiple=1)

    def test_data_value_input(self):
        class FakeSession:
            result = 32767

            def _require(self, capability):
                self.capability = capability

            def _request(self, method, params):
                self.request = method, params
                return self.result

        session = FakeSession()
        control = InputNamespace(session)
        self.assertEqual(control.data_value(), 32767)
        self.assertEqual(session.capability, "input.data_value")
        self.assertEqual(session.request, ("input.data_value", {"logarithmic": False}))
        session.result = -32767
        self.assertEqual(control.data_value(True), -32767)
        self.assertEqual(session.request[1], {"logarithmic": True})
        for value in (1, None, "true"):
            with self.subTest(value=value), self.assertRaises(oswald.ValidationError):
                control.data_value(value)
        for value in (True, -32768, 32768, 1.0, None):
            session.result = value
            with self.subTest(value=value), self.assertRaises(oswald.ConnectionError):
                control.data_value()

    def test_exports_and_version_range(self):
        self.assertEqual(oswald.__version__, "1.0.0")
        self.assertIn(oswald.ValidationError, oswald.ValidationError.__mro__)

    def test_descriptions_are_immutable(self):
        project = oswald.ProjectInfo("doc", 1, 2, 6371.0, {}, None)
        with self.assertRaises(dataclasses.FrozenInstanceError):
            project.revision = 3

    def test_layer_ref_is_opaque(self):
        ref = oswald.LayerRef("layer-1")
        self.assertEqual(ref.id, "layer-1")

    def test_strict_numeric_validation(self):
        self.assertEqual(_number(-32767, "value_ft", -32767, 32767), -32767.0)
        self.assertEqual(_number(32767.0, "value_ft", -32767, 32767), 32767.0)
        for value in (True, float("nan"), float("inf"), -32768, 32768):
            with self.assertRaises(oswald.ValidationError):
                _number(value, "value_ft", -32767, 32767)

    def test_radius_selection_arguments_and_validation(self):
        class FakeSession:
            def _require(self, capability):
                self.capability = capability

            def _mutation(self, method, params, wait):
                return method, params, wait

        session = FakeSession()
        selection = SelectionNamespace(session)
        arguments = dict(longitude_deg=180, latitude_deg=-90, radius_km=5,
                         falloff_percent=100)
        result = selection.by_radius(**arguments, wait=False)
        self.assertEqual(session.capability, "selection.by_radius")
        self.assertEqual(result, ("selection.by_radius", arguments, False))
        for field, value in (("longitude_deg", 181), ("latitude_deg", -91),
                             ("radius_km", 0), ("radius_km", -1),
                             ("radius_km", float("inf")), ("falloff_percent", -1),
                             ("radius_km", 10 ** 400),
                             ("falloff_percent", 101), ("longitude_deg", True)):
            invalid = dict(arguments)
            invalid[field] = value
            with self.subTest(field=field, value=value), self.assertRaises(oswald.ValidationError):
                selection.by_radius(**invalid)

    def test_wire_frames_are_big_endian_and_bounded(self):
        frame = encode_frame(b"{}")
        self.assertEqual(struct.unpack("!I", frame[:4])[0], 2)
        self.assertEqual(frame[4:], b"{}")
        with self.assertRaises(ValueError):
            encode_frame(b"")
        with self.assertRaises(ValueError):
            encode_frame(b"x" * (1024 * 1024 + 1))

    def test_workflow_description_types_are_immutable(self):
        brush = oswald.BrushDescription("elevation", "Elevation Brush", "Paint", "elevation")
        filter_description = oswald.FilterDescription("fill", "Fill", "Filter", ("replace", "maximum"))
        selection = oswald.SelectionInfo(True, 0.25)
        with self.assertRaises(dataclasses.FrozenInstanceError):
            brush.id = "changed"
        with self.assertRaises(dataclasses.FrozenInstanceError):
            filter_description.operations = ("replace",)
        with self.assertRaises(dataclasses.FrozenInstanceError):
            selection.coverage = 1.0

    def test_job_progress_event_is_immutable(self):
        event = oswald.ProgressEvent("request-1", 0.25, "preparation", "ReadingInput", 1, 1024)
        self.assertEqual(event.request_id, "request-1")
        self.assertEqual(event.fraction, 0.25)
        with self.assertRaises(dataclasses.FrozenInstanceError):
            event.fraction = 1.0

    def test_job_progress_and_wait_callbacks_delegate_to_session(self):
        class FakeSession:
            def _job_progress(self, job):
                return (oswald.ProgressEvent(job.request_id, 0.5, "preparation", "Preparing", 1, 1024),)

            def _wait_job(self, job, timeout=None, poll_interval=0.05, progress_callback=None):
                if progress_callback:
                    progress_callback(oswald.ProgressEvent(job.request_id, 1.0))
                return oswald.MutationResult(changed=True)

        job = oswald.Job("request-1", _session=FakeSession())
        events = job.progress()
        self.assertEqual(events[0].fraction, 0.5)
        observed = []
        result = job.wait(progress_callback=observed.append)
        self.assertTrue(result.changed)
        self.assertEqual(observed[0].fraction, 1.0)


if __name__ == "__main__":
    unittest.main()

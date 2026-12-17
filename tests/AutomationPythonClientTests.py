import dataclasses
import struct
import sys
import unittest

sys.path.insert(0, "python")

import oswald
from oswald._transport import encode_frame
from oswald.client import _number


class PythonClientTests(unittest.TestCase):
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

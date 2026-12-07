"""Synthetic, game-data-free regression tests for legacy texcoord shaders."""
import importlib.util
import pathlib
import struct
import subprocess
import sys
import tempfile
import unittest

ROOT = pathlib.Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / 'tools/d3d9-shaders'))
spec = importlib.util.spec_from_file_location('translator', ROOT / 'tools/d3d9-shaders/d3d9-vers-spirv.py')
tr = importlib.util.module_from_spec(spec)
spec.loader.exec_module(tr)


def shader(minor):
    # ps_1_x; texcoord t1; mov r0,t1; end
    return struct.pack('<7I', 0xffff0100 | minor, 64, 0xb00f0001,
                       1, 0x800f0000, 0xb0e40001, 0xffff)


class LegacyTexcoord(unittest.TestCase):
    def test_valid_versions_compile_and_validate(self):
        for minor in (1, 2, 3):
            with self.subTest(minor=minor), tempfile.TemporaryDirectory() as tmp:
                t = tr.Traducteur(shader(minor))
                glsl = t.glsl()
                # UVW are saturated and W is forced to 1, never sampled as a texture.
                self.assertIn('clamp(it1.xyz, vec3(0.0), vec3(1.0)), 1.0', glsl)
                self.assertEqual(t.samplers, {})
                path = pathlib.Path(tmp) / 'test.frag'
                path.write_text(glsl)
                out = pathlib.Path(tmp) / 'test.spv'
                subprocess.run(['glslangValidator', '-V', str(path), '-o', str(out)],
                               check=True, capture_output=True)
                subprocess.run(['spirv-val', str(out)], check=True, capture_output=True)

    def test_ps14_not_silently_given_ps11_semantics(self):
        with self.assertRaises(tr.NonGere):
            tr.Traducteur(shader(4)).glsl()


if __name__ == '__main__':
    unittest.main()

"""Cleanup must preserve source, dependencies and published artifacts."""
import importlib.util
from pathlib import Path
import tempfile
import unittest

spec = importlib.util.spec_from_file_location('repo_clean', Path(__file__).resolve().parents[1] / 'scripts/clean.py')
clean = importlib.util.module_from_spec(spec)
spec.loader.exec_module(clean)


class CleanupTest(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name)

    def file(self, name, content='keep'):
        p = self.root / name
        p.parent.mkdir(parents=True, exist_ok=True)
        p.write_text(content)
        return p

    def test_outputs_only_and_tracked_binaries_preserved(self):
        output = self.file('psp/gateway_config_app/main.o')
        self.file('psp/gateway_config_app/assets/ICON0.PNG')
        self.file('psp/gateway_config_app/fixture.prx')
        self.file('artifacts/release.zip')
        self.file('.build-tools/compiler')
        self.file('.build/tests/test')
        paths = clean.plan(self.root, 'remotejoy-minus/pico2w/build-gateway',
                           {Path('psp/gateway_config_app/fixture.prx')})
        self.assertEqual(set(paths), {output, self.root / '.build'})

    def test_tracked_python_cache_is_disposable(self):
        self.file('tests/__pycache__/old.pyc')
        self.assertEqual(clean.plan(self.root, 'custom', {Path('tests/__pycache__/old.pyc')}),
                         [self.root / 'tests/__pycache__'])

    def test_interrupted_default_configure(self):
        self.file('remotejoy-minus/pico2w/build-gateway/CMakeFiles/partial')
        self.assertEqual(clean.plan(self.root, 'remotejoy-minus/pico2w/build-gateway', set()),
                         [self.root / 'remotejoy-minus/pico2w/build-gateway'])

    def test_valid_custom_cmake_directory(self):
        self.file('custom/CMakeCache.txt', 'CMAKE_HOME_DIRECTORY:INTERNAL=' + str(self.root / 'remotejoy-minus/pico2w'))
        self.assertEqual(clean.plan(self.root, 'custom', set()), [self.root / 'custom'])

    def test_unsafe_paths_rejected_before_removal(self):
        output = self.file('psp/app/main.o')
        self.file('unknown/source.c')
        for path in ['.', '..', '../outside', '.git', '.build-tools', 'artifacts', 'unknown']:
            with self.subTest(path=path), self.assertRaises(ValueError):
                clean.plan(self.root, path, set())
        self.assertTrue(output.exists())

    def test_symlink_and_tracked_build_content_rejected(self):
        self.file('.build-tools/compiler')
        (self.root / '.build').symlink_to(self.root / '.build-tools', target_is_directory=True)
        with self.assertRaises(ValueError):
            clean.plan(self.root, 'custom', set())
        (self.root / '.build').unlink()
        self.file('.build/source.c')
        with self.assertRaises(ValueError):
            clean.plan(self.root, 'custom', {Path('.build/source.c')})


if __name__ == '__main__':
    unittest.main()

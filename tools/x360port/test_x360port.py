"""Generic SDK migration regressions; no disc or executable is needed."""
import tempfile
import unittest
from pathlib import Path
from types import SimpleNamespace
from unittest.mock import patch

import x360port as portkit


class GenericProjectTests(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.port = portkit.Port(self.temp.name)
        (self.port.project / 'src').mkdir(parents=True)
        self.port.build.mkdir()

    def test_template_adaptation_is_idempotent(self):
        sdk = self.port.dir / 'sdk'
        cmake = sdk / 'lib/cmake/rexglue'
        cmake.mkdir(parents=True)
        (cmake / 'rexglue_codegen.cmake').write_text(
            'COMMAND ${ARG_TOOL} codegen "${ARG_MANIFEST}" --depfile "${depfile}"\n')
        self.port.manifest.write_text('[project]\nname = "game"\n')
        (self.port.project / 'CMakeLists.txt').write_text(
            'find_package(rexglue 0.12.0 REQUIRED CONFIG)\n'
            'rexglue_project(game OUTPUT_DIR generated/default)\n'
            'add_executable(game src/main.cpp)\nrexglue_setup_target(game)\n')
        (self.port.project / 'src/main.cpp').write_text(
            '#include <rex/app/title_app.h>\n'
            '#include "generated/default/game_init.h"\n'
            'class GameApp : public rex::app::TitleApp {\n public:\n'
            '  GameApp() : TitleApp("game", kPPCImageConfig) {}\n};\nREX_TITLE_APP(GameApp)\n')
        with patch.object(portkit, 'build_prefix', return_value=sdk), \
                patch.object(portkit, 'unicorn_dir', return_value=self.port.dir / 'unicorn'):
            portkit.generic_project(self.port)
            before = {p: p.read_bytes() for p in self.port.project.rglob('*') if p.is_file()}
            portkit.generic_project(self.port)
        self.assertEqual(before, {p: p.read_bytes() for p in before})
        main = (self.port.project / 'src/main.cpp').read_text()
        self.assertIn('OnTitleLaunch(rex::kernel::TitleRuntime& title)', main)
        self.assertIn('X360PORT_DUMP_IMAGE', main)
        self.assertIn('title.GetMembase().GetBase()', main)
        cm = (self.port.project / 'CMakeLists.txt').read_text()
        self.assertIn('target_sources(game PRIVATE src/x360port_host.cpp)', cm)
        self.assertIn('port_input_stage(game)', cm)
        self.assertIn('X360PORT_FALLBACK', cm)
        self.assertIn('codegen --max_jump_table_entries=4096',
                      (self.port.project / 'x360port_codegen.cmake').read_text())

    def test_compile_never_runs_the_executable(self):
        with patch.object(portkit, 'generic_project'), \
                patch.object(portkit, 'need', side_effect=lambda name: name), \
                patch.object(portkit, 'msvc_env_present', return_value=True), \
                patch.object(portkit, 'parallel_args', return_value=['--parallel', '4']), \
                patch.object(portkit, 'run') as run, \
                patch.object(portkit, 'step_scan') as scan:
            portkit.step_compile(self.port, SimpleNamespace(jobs=4, force=False))
        scan.assert_not_called()
        self.assertEqual(len(run.call_args_list), 2)
        self.assertTrue(all(call.args[0][0] == 'cmake' for call in run.call_args_list))
        self.assertIn('4', run.call_args_list[-1].args[0])

    def test_video_settings_use_upstream_names(self):
        (self.port.dir / 'pc-settings.ini').write_text(
            '[video]\nresolution_scale=2\nvsync=0\nletterbox=1\ngpu=0\n')
        options = portkit.video_options(self.port)
        self.assertIn('--gpu.resolution_scale_x=2', options)
        self.assertIn('--gpu.resolution_scale_y=2', options)
        self.assertIn('--gpu.vsync=false', options)
        self.assertIn('--gpu.xenos.present_letterbox=true', options)
        self.assertIn('--gpu.d3d12.adapter=0', options)


if __name__ == '__main__':
    unittest.main()

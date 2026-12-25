"""End-to-end FSM policy tool tests using a small Q-2020.03-style export."""

import gzip
import hashlib
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest


TOOL = Path(__file__).resolve().parents[2] / 'tools/vcs/update_fsm_exclusions.py'


class FsmReviewTest(unittest.TestCase):
    def setUp(self):
        workspace = tempfile.TemporaryDirectory()
        self.addCleanup(workspace.cleanup)
        self.root = Path(workspace.name)
        self.cov = self.root / 'vcs-coverage'
        self.review = self.cov / 'fsm-review'
        self.sheet = self.review / 'review.txt'
        self.dump = self.review / 'fullexclude_module.fsm'
        self.output = self.review / 'candidate'
        self.source = self.root / 'rtl/Unit.sv'
        self.report = self.review / 'report/mod1.html'
        self.report.parent.mkdir(parents=True)
        self.source.parent.mkdir()
        (self.cov / 'rtl').mkdir()
        self.source.write_text('module Unit;\n`ifndef SYNTHESIS\n`endif\nendmodule\n')
        (self.cov / 'rtl/Unit.sv').write_text(
            'module Unit;\n//VCS coverage off\n`ifndef SYNTHESIS\n`endif\n//VCS coverage on\nendmodule\n')
        self.baseline = self.root / 'old.el'
        self.baseline.write_text('CHECKSUM: "1 2"\nMODULE: OldUnit\nFsm load "11"\n'
                                 'Transition \'h1->\'h0 "1->0"\n')
        template = ['// Usage:', '//   Fsm <fsm-name> "<fsm-checksum>"',
                    '//   // Transition \'h0->\'h1 "0->1"', '// CHECKSUM: "10 20"',
                    '// ANNOTATION: "ModuleName: Unit"', '// MODULE: Unit']
        shape = ['<fsm><fsmdef name="Unit" chksum="20"><fsmshape>']
        html = ['FSM Coverage for Module : <a href="mod1.html">Unit</a>']
        for name, checksum in [('load', 11), ('store', 12)]:
            template.extend(['// Fsm {} "{}"'.format(name, checksum), '// State \'h1 "1"',
                             '// Transition \'h0->\'h1 "0->1"', '// Transition \'h1->\'h0 "1->0"'])
            shape.append('''<fsmfsm name="{}" chksum="{}">
              <state id="7" value="0" name="'h0"/><state id="4" value="1" name="'h1"/>
              <transition fromid="7" toid="4"/><transition fromid="4" toid="7"/>
              </fsmfsm>'''.format(name, checksum))
            html.append('''<caption><b>Summary for FSM :: {}</b></caption>
              <td nowrap>'h0->'h1</td><td class="rt">15</td><td>Covered</td>
              <td nowrap>'h1->'h0</td><td class="rt">21</td><td>Not&nbsp;Covered</td>'''.format(name))
        html.extend(['</div>', 'FSM Coverage for Instance : <a href="inst">dut.u</a>', html[1]])
        self.report.write_text('\n'.join(html))
        self.dump.write_text('\n'.join(template))
        shape.append('</fsmshape></fsmdef></fsm>')
        db = self.cov / 'template.vdb/snps/coverage/db'
        for name, contents in [('design/verilog.design.xml', '<srcdef name="Unit" chksum="10"/>'),
                               ('shape/fsm.verilog.shape.xml', ''.join(shape))]:
            (db / name).parent.mkdir(parents=True)
            with gzip.open(str(db / name), 'wt') as stream:
                stream.write(contents)

    def tool(self, command, *options, error=None):
        args = [sys.executable, '-B', str(TOOL), command, '--coverage-dir', str(self.cov)]
        if command == 'diff':
            args.extend(['--baseline', str(self.baseline)])
        result = subprocess.run(args + list(options), cwd=str(self.root), stdout=subprocess.PIPE,
                                stderr=subprocess.PIPE, universal_newlines=True)
        if error:
            self.assertNotEqual(result.returncode, 0)
            self.assertIn(error, result.stderr)
        else:
            self.assertEqual(result.returncode, 0, result.stderr)
        return result.stdout

    def test_review_and_generate(self):
        log = self.tool('diff', '--write-review')
        self.assertIn('OldUnit/load => Unit/load', log)
        self.assertIn('Missed module transitions: 2/4', log)
        original = self.sheet.read_text()
        self.assertEqual(original.count('[ ] Unit/'), 4)
        self.assertFalse(self.output.exists())
        self.tool('generate', error='no reviewed exclusions')
        self.tool('diff', '--write-review', error='File exists')
        self.assertEqual(self.sheet.read_text(), original)

        lines = original.splitlines()
        for i, line in enumerate(lines):
            if 'Unit/load/1->0' in line or 'Unit/store/0->1' in line:
                lines[i] = line.replace('[ ]', '[x]') + ' reviewed example'
        self.sheet.write_text('\n'.join(lines))
        self.tool('generate')
        el = (self.output / 'fsm_exclusions.el').read_text()
        self.assertEqual(el.count('MODULE: Unit'), 1)
        self.assertIn('CHECKSUM: "10 20"', el)
        self.assertEqual(el.count('Transition '), 2)
        self.assertIn('Fsm load "11"\n// reviewed example\nTransition \'h1->\'h0 "1->0"', el)
        self.assertIn('Fsm store "12"\n// reviewed example\nTransition \'h0->\'h1 "0->1"', el)
        digest = hashlib.sha256(self.source.read_bytes()).hexdigest()
        self.assertEqual((self.output / 'fsm_exclusions.sha256').read_text(), digest + '  Unit.sv\n')

    def test_reject_invalid_or_stale_reviews_before_writing(self):
        self.tool('diff', '--write-review')
        original = self.sheet.read_text()
        self.sheet.write_text(original.replace('[ ] Unit/', '[x] Unit/', 1))
        self.tool('generate', error='missing exclusion reason')
        self.sheet.write_text(original.replace('load/1->0', 'load/2->0'))
        self.tool('generate', error='stale or edited')
        self.sheet.write_text(original)
        self.source.write_text('module Unit; endmodule\n')
        self.tool('generate', error='staged RTL')
        (self.cov / 'rtl/Unit.sv').write_bytes(self.source.read_bytes())
        self.tool('generate', error='stale or edited')
        self.assertFalse(self.output.exists())

    def test_reject_bad_dump_or_incomplete_report(self):
        original = self.dump.read_text()
        for old, new, error in [('MODULE:', 'INSTANCE:', 'module dump'),
                                ('"10 20"', '"30 20"', 'disagree'),
                                ('"11"', '"99"', 'disagree'),
                                ('"0->1"', '"2->1"', 'disagree'),
                                ('Fsm store', 'Fsm load', 'duplicate')]:
            with self.subTest(new=new):
                self.dump.write_text(original.replace(old, new))
                self.tool('diff', error=error)
        self.dump.write_text(original)
        self.report.unlink()
        self.tool('diff', error='module transitions do not match')

    def test_export_requires_runs_and_preserves_previous_work(self):
        self.tool('export', error='no runs/')
        (self.cov / 'runs/example/test.vdb').mkdir(parents=True)
        self.tool('export', error='not empty')
        self.assertTrue(self.dump.exists())


if __name__ == '__main__':
    unittest.main()

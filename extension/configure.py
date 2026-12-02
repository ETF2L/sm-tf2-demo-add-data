# vim: set ts=2 sw=2 tw=99 et:
# Copyright 2026 ETF2L Contributors, Dave
#
# Configures the AMBuild build of the demoadddata extension, for example:
#   python configure.py --sm-path=/build/sourcemod --mms-path=/build/metamod \
#     --hl2sdk-root=/build --tfdemo-path=/build/tfdemo --targets=x86,x86_64 --enable-optimize
import sys

try:
  from ambuild2 import run
except ImportError:
  sys.stderr.write('AMBuild 2.2 or later must be installed to build this extension.\n')
  sys.exit(1)

parser = run.BuildParser(sourcePath=sys.path[0], api='2.2')
parser.options.add_argument('--hl2sdk-root', type=str, dest='hl2sdk_root', default=None,
                            help='Folder holding hl2sdk-tf2')
parser.options.add_argument('--mms-path', type=str, dest='mms_path', default=None,
                            help='Path to Metamod:Source')
parser.options.add_argument('--sm-path', type=str, dest='sm_path', default=None,
                            help='Path to SourceMod (with its submodules)')
parser.options.add_argument('--tfdemo-path', type=str, dest='tfdemo_path', default=None,
                            help="Path to tf-demo-parser-cpp's unpacked source tarball (libtfdemo, for the entity pose splice)")
parser.options.add_argument('--enable-debug', action='store_const', const='1', dest='debug',
                            help='Enable debugging symbols')
parser.options.add_argument('--enable-optimize', action='store_const', const='1', dest='opt',
                            help='Enable optimization')
parser.options.add_argument('--targets', type=str, dest='targets', default='x86,x86_64',
                            help='Target architectures, separated by commas')
parser.Configure()

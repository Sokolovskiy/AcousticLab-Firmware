"""Compile actual classifier C and synthetic backend tests without a device."""
import os
from pathlib import Path
import subprocess

ROOT = Path(__file__).resolve().parents[1]
OUT = ROOT / 'out' / 'stage20' / 'host'
OUT.mkdir(parents=True, exist_ok=True)
CC = os.environ.get('AUDIO_TEST_CC', 'gcc')
FLAGS = [CC, '-std=c11', '-O2', '-Wall', '-Wextra', '-Werror', '-Wpedantic',
         '-I' + str(ROOT / 'components/audio_classifier/include')]
subprocess.run(FLAGS + ['-Dcalloc=test_calloc', '-Dfree=test_free', '-c',
    str(ROOT / 'components/audio_classifier/audio_classifier.c'),
    '-o', str(OUT / 'classifier.o')], check=True)
subprocess.run(FLAGS + ['-DCLASSIFIER_HOST_TEST',
    str(ROOT / 'tests/classifier_harness.c'), str(OUT / 'classifier.o'),
    '-o', str(OUT / 'classifier.exe')], check=True)
subprocess.run([str(OUT / 'classifier.exe')], check=True)

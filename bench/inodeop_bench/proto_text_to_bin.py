# Lint as: python3
"""Deserialize text proto files and save them in binary format.

This script can load text proto files and save them as binary proto files.
Useful when using protobufs as configuration files and the application does
not support text protobufs (e.g. it uses the protobuf lite version).
"""

import argparse
import sys

import inodeop_pb2

def _parse_args(argv):
  parser = argparse.ArgumentParser(description=__doc__)
  parser.add_argument('--text-proto', dest='text_proto_filename', help='Path to the text proto file.')
  parser.add_argument('--bin-proto', dest='bin_proto_filename', help='Path to the bin proto file.')
  return parser.parse_args(argv)

def proto_text_to_bin(text_proto_filename, bin_proto_filename):
  text_proto = ""
  with open(text_proto_filename, 'r') as f:
    text_proto = f.read()
  inodeop_config = inodeop_pb2.ParseFromString(text_proto)
  with open(bin_proto_filename, 'wb') as f:
    f.write(inodeop_pb2.SerializeToString(inodeop_config))

def main(argv):
  args = _parse_args(argv)
  proto_text_to_bin(args.filename)

if __name__ == '__main__':
  main(sys.argv[1:])

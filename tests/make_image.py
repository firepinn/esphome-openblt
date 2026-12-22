"""Writes a stand-in for a firmware image, enough to compile the tests."""
import pathlib

image = bytearray(4096)
image[512:524] = b"MY-FW 1.2.3\0"
(pathlib.Path(__file__).parent / "firmware.bin").write_bytes(image)

"""Minimal binary-XML (AXML) reader: enough to read one attribute out of
AndroidManifest.xml without pulling in apktool."""

import struct
import zipfile

RES_STRING_POOL = 0x0001
RES_XML_START_ELEMENT = 0x0102
TYPE_INT_BOOLEAN = 0x12
UTF8_FLAG = 1 << 8


def _string_pool(data, offset):
    header_size, chunk_size = struct.unpack_from("<HI", data, offset + 2)
    string_count, style_count, flags, strings_start = struct.unpack_from("<IIII", data, offset + 8)
    offsets = struct.unpack_from(f"<{string_count}I", data, offset + header_size)
    base = offset + strings_start
    strings = []
    for rel in offsets:
        pos = base + rel
        if flags & UTF8_FLAG:
            # Length prefix in UTF-16 code units, then in UTF-8 bytes, then the
            # bytes themselves; each length is 1 byte, or 2 when the high bit
            # of the first byte is set.
            pos += 2 if data[pos] & 0x80 else 1
            length = data[pos]
            pos += 1
            if length & 0x80:
                length = ((length & 0x7F) << 8) | data[pos]
                pos += 1
            strings.append(data[pos:pos + length].decode("utf-8", "replace"))
        else:
            length = struct.unpack_from("<H", data, pos)[0]
            pos += 2
            if length & 0x8000:
                length = ((length & 0x7FFF) << 16) | struct.unpack_from("<H", data, pos)[0]
                pos += 2
            strings.append(data[pos:pos + length * 2].decode("utf-16-le", "replace"))
    return strings, chunk_size


def read_manifest_attribute(apk_path, element, attribute):
    """Returns the raw integer value of android:<attribute> on <element>.

    Booleans come back as 1/0, ints as themselves, absent attributes as None.
    """
    with zipfile.ZipFile(apk_path) as apk:
        data = apk.read("AndroidManifest.xml")

    if struct.unpack_from("<H", data, 0)[0] != 0x0003:
        raise ValueError("not a binary AndroidManifest.xml")

    strings = []
    offset = struct.unpack_from("<H", data, 2)[0]
    while offset < len(data):
        chunk_type, header_size, chunk_size = struct.unpack_from("<HHI", data, offset)
        if chunk_size == 0:
            break
        if chunk_type == RES_STRING_POOL:
            strings, _ = _string_pool(data, offset)
        elif chunk_type == RES_XML_START_ELEMENT:
            name_index = struct.unpack_from("<I", data, offset + 20)[0]
            tag = strings[name_index] if name_index < len(strings) else ""
            if tag == element:
                attr_start, attr_size, attr_count = struct.unpack_from("<HHH", data, offset + 24)
                # attributeStart is relative to the end of the chunk header.
                cursor = offset + header_size + attr_start
                for _ in range(attr_count):
                    _ns, name_i, _raw, _size, _res0, data_type, value = struct.unpack_from(
                        "<IIIHBBI", data, cursor
                    )
                    attr_name = strings[name_i] if name_i < len(strings) else ""
                    if attr_name == attribute:
                        if data_type == TYPE_INT_BOOLEAN:
                            return 1 if value else 0
                        return value
                    cursor += attr_size
        offset += chunk_size
    return None

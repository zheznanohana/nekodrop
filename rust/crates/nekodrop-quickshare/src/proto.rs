// SPDX-License-Identifier: GPL-2.0-only
//! Compact zero-dependency Protobuf wire codec for Quick Share Nearby Connections
//! (`OfflineFrame`, `WireFormat` Introduction/Response/FileMetadata/TextMetadata,
//! and `Ukey2Message`).

use std::io;

pub fn encode_varint(mut v: u64, out: &mut Vec<u8>) {
    loop {
        let mut b = (v & 0x7F) as u8;
        v >>= 7;
        if v != 0 {
            b |= 0x80;
            out.push(b);
        } else {
            out.push(b);
            break;
        }
    }
}

pub fn decode_varint(buf: &[u8], pos: &mut usize) -> io::Result<u64> {
    let mut val = 0u64;
    let mut shift = 0u32;
    while *pos < buf.len() && shift < 64 {
        let b = buf[*pos];
        *pos += 1;
        val |= ((b & 0x7F) as u64) << shift;
        if b & 0x80 == 0 {
            return Ok(val);
        }
        shift += 7;
    }
    Err(io::Error::new(io::ErrorKind::InvalidData, "truncated varint"))
}

pub fn write_tag(field: u32, wire_type: u8, out: &mut Vec<u8>) {
    encode_varint(((field as u64) << 3) | (wire_type as u64), out);
}

pub fn write_varint_field(field: u32, val: u64, out: &mut Vec<u8>) {
    write_tag(field, 0, out);
    encode_varint(val, out);
}

pub fn write_bytes_field(field: u32, data: &[u8], out: &mut Vec<u8>) {
    write_tag(field, 2, out);
    encode_varint(data.len() as u64, out);
    out.extend_from_slice(data);
}

pub fn write_string_field(field: u32, s: &str, out: &mut Vec<u8>) {
    write_bytes_field(field, s.as_bytes(), out);
}

#[derive(Debug, Clone)]
pub enum WireValue<'a> {
    Varint(u64),
    Bytes(&'a [u8]),
}

pub fn parse_fields(buf: &[u8]) -> io::Result<Vec<(u32, WireValue<'_>)>> {
    let mut pos = 0usize;
    let mut out = Vec::new();
    while pos < buf.len() {
        let tag = decode_varint(buf, &mut pos)?;
        let field = (tag >> 3) as u32;
        let wire = (tag & 7) as u8;
        match wire {
            0 => {
                let v = decode_varint(buf, &mut pos)?;
                out.push((field, WireValue::Varint(v)));
            }
            1 => {
                if pos + 8 > buf.len() {
                    return Err(io::Error::new(io::ErrorKind::InvalidData, "truncated fixed64"));
                }
                pos += 8;
            }
            2 => {
                let len = decode_varint(buf, &mut pos)? as usize;
                let end = pos
                    .checked_add(len)
                    .ok_or_else(|| io::Error::new(io::ErrorKind::InvalidData, "length overflow"))?;
                if end > buf.len() {
                    return Err(io::Error::new(io::ErrorKind::InvalidData, "truncated bytes"));
                }
                out.push((field, WireValue::Bytes(&buf[pos..end])));
                pos = end;
            }
            5 => {
                if pos + 4 > buf.len() {
                    return Err(io::Error::new(io::ErrorKind::InvalidData, "truncated fixed32"));
                }
                pos += 4;
            }
            _ => {
                return Err(io::Error::new(
                    io::ErrorKind::InvalidData,
                    format!("unsupported protobuf wire type {wire}"),
                ));
            }
        }
    }
    Ok(out)
}

/// Quick Share file metadata inside an IntroductionFrame.
#[derive(Debug, Clone, PartialEq, Eq)]
pub struct FileMetadata {
    pub name: String,
    pub size: u64,
    pub payload_id: i64,
    pub mime_type: String,
}

/// Quick Share text/URL metadata inside an IntroductionFrame.
#[derive(Debug, Clone, PartialEq, Eq)]
pub struct TextMetadata {
    pub title: String,
    pub is_url: bool,
    pub size: u64,
    pub payload_id: i64,
}

#[derive(Debug, Clone, PartialEq, Eq)]
pub struct IntroductionFrame {
    pub files: Vec<FileMetadata>,
    pub texts: Vec<TextMetadata>,
}

impl FileMetadata {
    pub fn encode(&self) -> Vec<u8> {
        let mut out = Vec::new();
        write_string_field(1, &self.name, &mut out);
        write_varint_field(3, self.size, &mut out);
        write_varint_field(4, self.payload_id as u64, &mut out);
        if !self.mime_type.is_empty() {
            write_string_field(5, &self.mime_type, &mut out);
        }
        out
    }

    pub fn decode(buf: &[u8]) -> io::Result<Self> {
        let mut name = String::new();
        let mut size = 0u64;
        let mut payload_id = 0i64;
        let mut mime_type = String::new();
        for (f, v) in parse_fields(buf)? {
            match (f, v) {
                (1, WireValue::Bytes(b)) => name = String::from_utf8_lossy(b).into_owned(),
                (3, WireValue::Varint(n)) => size = n,
                (4, WireValue::Varint(n)) => payload_id = n as i64,
                (5, WireValue::Bytes(b)) => mime_type = String::from_utf8_lossy(b).into_owned(),
                _ => {}
            }
        }
        Ok(Self {
            name,
            size,
            payload_id,
            mime_type,
        })
    }
}

impl TextMetadata {
    pub fn encode(&self) -> Vec<u8> {
        let mut out = Vec::new();
        write_string_field(1, &self.title, &mut out);
        write_varint_field(2, if self.is_url { 2 } else { 1 }, &mut out);
        write_varint_field(3, self.size, &mut out);
        write_varint_field(4, self.payload_id as u64, &mut out);
        out
    }

    pub fn decode(buf: &[u8]) -> io::Result<Self> {
        let mut title = String::new();
        let mut is_url = false;
        let mut size = 0u64;
        let mut payload_id = 0i64;
        for (f, v) in parse_fields(buf)? {
            match (f, v) {
                (1, WireValue::Bytes(b)) => title = String::from_utf8_lossy(b).into_owned(),
                (2, WireValue::Varint(t)) => is_url = t == 2,
                (3, WireValue::Varint(n)) => size = n,
                (4, WireValue::Varint(n)) => payload_id = n as i64,
                _ => {}
            }
        }
        Ok(Self {
            title,
            is_url,
            size,
            payload_id,
        })
    }
}

/// Top-level Quick Share `Frame` (v1) carrying Introduction, ConnectionResponse, or Cancel.
#[derive(Debug, Clone, PartialEq, Eq)]
pub enum QuickShareFrame {
    Introduction(IntroductionFrame),
    ConnectionResponse { accepted: bool },
    Cancel,
}

impl QuickShareFrame {
    pub fn encode(&self) -> Vec<u8> {
        let mut v1 = Vec::new();
        match self {
            QuickShareFrame::Introduction(intro) => {
                write_varint_field(1, 1, &mut v1); // INTRODUCTION = 1
                let mut body = Vec::new();
                for f in &intro.files {
                    write_bytes_field(1, &f.encode(), &mut body);
                }
                for t in &intro.texts {
                    write_bytes_field(2, &t.encode(), &mut body);
                }
                write_bytes_field(2, &body, &mut v1);
            }
            QuickShareFrame::ConnectionResponse { accepted } => {
                write_varint_field(1, 2, &mut v1); // RESPONSE = 2
                let mut body = Vec::new();
                write_varint_field(1, if *accepted { 1 } else { 2 }, &mut body); // ACCEPT=1, REJECT=2
                write_bytes_field(3, &body, &mut v1);
            }
            QuickShareFrame::Cancel => {
                write_varint_field(1, 4, &mut v1); // CANCEL = 4
            }
        }
        let mut outer = Vec::new();
        write_varint_field(1, 1, &mut outer); // version = V1
        write_bytes_field(2, &v1, &mut outer);
        outer
    }

    pub fn decode(buf: &[u8]) -> io::Result<Self> {
        let mut v1_bytes: Option<&[u8]> = None;
        for (f, v) in parse_fields(buf)? {
            if f == 2 {
                if let WireValue::Bytes(b) = v {
                    v1_bytes = Some(b);
                }
            }
        }
        let v1 = v1_bytes.ok_or_else(|| io::Error::new(io::ErrorKind::InvalidData, "missing v1 frame"))?;
        let mut kind = 0u64;
        let mut intro_raw: Option<&[u8]> = None;
        let mut resp_raw: Option<&[u8]> = None;
        for (f, v) in parse_fields(v1)? {
            match (f, v) {
                (1, WireValue::Varint(k)) => kind = k,
                (2, WireValue::Bytes(b)) => intro_raw = Some(b),
                (3, WireValue::Bytes(b)) => resp_raw = Some(b),
                _ => {}
            }
        }
        match kind {
            1 => {
                let mut files = Vec::new();
                let mut texts = Vec::new();
                if let Some(raw) = intro_raw {
                    for (f, v) in parse_fields(raw)? {
                        match (f, v) {
                            (1, WireValue::Bytes(b)) => files.push(FileMetadata::decode(b)?),
                            (2, WireValue::Bytes(b)) => texts.push(TextMetadata::decode(b)?),
                            _ => {}
                        }
                    }
                }
                Ok(QuickShareFrame::Introduction(IntroductionFrame { files, texts }))
            }
            2 => {
                let mut status = 0u64;
                if let Some(raw) = resp_raw {
                    for (f, v) in parse_fields(raw)? {
                        if f == 1 {
                            if let WireValue::Varint(s) = v {
                                status = s;
                            }
                        }
                    }
                }
                Ok(QuickShareFrame::ConnectionResponse {
                    accepted: status == 1,
                })
            }
            4 => Ok(QuickShareFrame::Cancel),
            _ => Err(io::Error::new(
                io::ErrorKind::InvalidData,
                format!("unknown QuickShareFrame kind {kind}"),
            )),
        }
    }
}

/// PayloadTransferFrame carrying a single file or control-bytes chunk.
#[derive(Debug, Clone, PartialEq, Eq)]
pub struct PayloadChunk {
    pub payload_id: i64,
    pub is_file: bool,
    pub total_size: u64,
    pub offset: u64,
    pub is_last: bool,
    pub body: Vec<u8>,
}

impl PayloadChunk {
    pub fn encode(&self) -> Vec<u8> {
        let mut hdr = Vec::new();
        write_varint_field(1, self.payload_id as u64, &mut hdr);
        write_varint_field(2, if self.is_file { 2 } else { 1 }, &mut hdr); // BYTES=1, FILE=2
        write_varint_field(3, self.total_size, &mut hdr);

        let mut chunk = Vec::new();
        write_varint_field(1, if self.is_last { 1 } else { 0 }, &mut chunk);
        write_varint_field(2, self.offset, &mut chunk);
        if !self.body.is_empty() {
            write_bytes_field(3, &self.body, &mut chunk);
        }

        let mut frame = Vec::new();
        write_varint_field(1, 1, &mut frame); // DATA = 1
        write_bytes_field(2, &hdr, &mut frame);
        write_bytes_field(3, &chunk, &mut frame);
        frame
    }

    pub fn decode(buf: &[u8]) -> io::Result<Self> {
        let mut hdr_raw = None;
        let mut chunk_raw = None;
        for (f, v) in parse_fields(buf)? {
            match (f, v) {
                (2, WireValue::Bytes(b)) => hdr_raw = Some(b),
                (3, WireValue::Bytes(b)) => chunk_raw = Some(b),
                _ => {}
            }
        }
        let mut payload_id = 0i64;
        let mut is_file = false;
        let mut total_size = 0u64;
        if let Some(h) = hdr_raw {
            for (f, v) in parse_fields(h)? {
                match (f, v) {
                    (1, WireValue::Varint(id)) => payload_id = id as i64,
                    (2, WireValue::Varint(t)) => is_file = t == 2,
                    (3, WireValue::Varint(sz)) => total_size = sz,
                    _ => {}
                }
            }
        }
        let mut offset = 0u64;
        let mut is_last = false;
        let mut body = Vec::new();
        if let Some(c) = chunk_raw {
            for (f, v) in parse_fields(c)? {
                match (f, v) {
                    (1, WireValue::Varint(fl)) => is_last = (fl & 1) != 0,
                    (2, WireValue::Varint(off)) => offset = off,
                    (3, WireValue::Bytes(b)) => body = b.to_vec(),
                    _ => {}
                }
            }
        }
        Ok(Self {
            payload_id,
            is_file,
            total_size,
            offset,
            is_last,
            body,
        })
    }
}

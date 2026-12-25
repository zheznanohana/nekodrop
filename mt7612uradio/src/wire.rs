// SPDX-License-Identifier: GPL-2.0-only
use std::io::{self, ErrorKind};
use tokio::io::{AsyncRead, AsyncReadExt, AsyncWrite, AsyncWriteExt};

const MAX_PAYLOAD: usize = 16384;
pub const RX: u16 = 2;

#[derive(Debug, PartialEq, Eq)]
pub enum Command {
    Transmit(Vec<u8>),
    Channel(u8),
    Filter([u8; 6]),
    Address([u8; 6]),
}

fn invalid(message: &'static str) -> io::Error {
    io::Error::new(ErrorKind::InvalidData, message)
}

pub async fn command(reader: &mut (impl AsyncRead + Unpin)) -> io::Result<Command> {
    let kind = reader.read_u16_le().await?;
    let reserved = reader.read_u16_le().await?;
    let length = reader.read_u32_le().await? as usize;
    let valid = match kind {
        3 => (18..=MAX_PAYLOAD).contains(&length),
        4 => length == 1,
        5 | 6 => length == 6,
        _ => false,
    };
    if reserved != 0 || !valid {
        return Err(invalid("invalid radio_link message header"));
    }
    let mut bytes = vec![0; length];
    reader.read_exact(&mut bytes).await?;
    match kind {
        3 => {
            let header_len = u16::from_le_bytes([bytes[2], bytes[3]]) as usize;
            if bytes[0] != 0 || !(8..=length - 10).contains(&header_len) {
                return Err(invalid("invalid transmit radiotap header"));
            }
            Ok(Command::Transmit(bytes.split_off(header_len)))
        }
        4 => Ok(Command::Channel(bytes[0])),
        5 => Ok(Command::Filter(bytes.try_into().unwrap())),
        6 => Ok(Command::Address(bytes.try_into().unwrap())),
        _ => unreachable!(),
    }
}

pub async fn message(
    writer: &mut (impl AsyncWrite + Unpin),
    kind: u16,
    payload: &[u8],
) -> io::Result<()> {
    if payload.len() > MAX_PAYLOAD {
        return Err(invalid("radio_link payload too large"));
    }
    let mut packet = Vec::with_capacity(8 + payload.len());
    packet.extend_from_slice(&kind.to_le_bytes());
    packet.extend_from_slice(&[0, 0]);
    packet.extend_from_slice(&(payload.len() as u32).to_le_bytes());
    packet.extend_from_slice(payload);
    writer.write_all(&packet).await
}

pub async fn hello(writer: &mut (impl AsyncWrite + Unpin), channel: u8) -> io::Result<()> {
    message(writer, 1, &[3, 0, 0, 0, channel, 20, 0, 0]).await
}

pub fn receive(frame: &[u8]) -> Vec<u8> {
    let mut bytes = Vec::with_capacity(8 + frame.len());
    // No optional fields, FCS, or padding.
    bytes.extend_from_slice(&[0, 0, 8, 0, 0, 0, 0, 0]);
    bytes.extend_from_slice(frame);
    bytes
}

#[cfg(test)]
mod tests {
    use super::*;

    #[tokio::test]
    async fn exchanges_messages_over_windows_named_pipe() {
        use tokio::net::windows::named_pipe::{ClientOptions, ServerOptions};
        let name = format!(r"\\.\pipe\nekodrop-mt7612u-test-{}", std::process::id());
        let server = ServerOptions::new().first_pipe_instance(true).reject_remote_clients(true).create(&name).unwrap();
        let mut client = ClientOptions::new().open(&name).unwrap();
        server.connect().await.unwrap();
        let mut server = server;
        hello(&mut server, 149).await.unwrap();
        let mut greeting = [0; 16];
        client.read_exact(&mut greeting).await.unwrap();
        assert_eq!(&greeting[8..], &[3, 0, 0, 0, 149, 20, 0, 0]);
        message(&mut client, 5, &[0, 0x25, 0, 1, 2, 3]).await.unwrap();
        assert_eq!(command(&mut server).await.unwrap(), Command::Filter([0, 0x25, 0, 1, 2, 3]));
    }

    #[tokio::test]
    async fn hello_matches_abi() {
        let mut output = Vec::new();
        hello(&mut output, 149).await.unwrap();
        assert_eq!(output, [1, 0, 0, 0, 8, 0, 0, 0, 3, 0, 0, 0, 149, 20, 0, 0]);
    }

    #[tokio::test]
    async fn parses_frames_and_commands() {
        let mut input = Vec::new();
        message(&mut input, 4, &[149]).await.unwrap();
        message(&mut input, 6, &[2, 3, 4, 5, 6, 7]).await.unwrap();
        message(&mut input, 3, &receive(&[0x80; 24])).await.unwrap();
        let mut reader = input.as_slice();
        assert_eq!(command(&mut reader).await.unwrap(), Command::Channel(149));
        assert_eq!(command(&mut reader).await.unwrap(), Command::Address([2, 3, 4, 5, 6, 7]));
        assert_eq!(command(&mut reader).await.unwrap(), Command::Transmit(vec![0x80; 24]));
    }

    #[tokio::test]
    async fn rejects_invalid_and_truncated_messages() {
        for payload in [&[3, 0, 0, 0, 1, 0, 0, 0][..], &[5, 0, 0, 0, 6, 0, 0, 0, 2], &[4, 0, 1, 0, 1, 0, 0, 0, 6]] {
            assert!(command(&mut &payload[..]).await.is_err());
        }
    }
}

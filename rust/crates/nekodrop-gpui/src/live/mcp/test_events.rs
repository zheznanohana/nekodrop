// SPDX-License-Identifier: GPL-2.0-only
//! A cursor belongs to one uninterrupted desktop/worker lifetime. Readers
//! keep their own position, so starting a test never resets another reader.
use super::{Access, now};
use serde_json::{Value, json};
use std::collections::VecDeque;
use uuid::Uuid;

const CAPACITY: usize = 512;
const PAGE: usize = 64;

pub(super) struct Journal {
    epoch: Uuid,
    tail: u64,
    rows: VecDeque<Value>,
}

impl Access {
    pub(in crate::live) fn record_test_event(&mut self, frame: &Value) {
        let Some(journal) = &mut self.test_events else { return };
        if frame["protocol"] != "airdrop" {
            return;
        }
        match frame["event"].as_str() {
            // The worker numbers requests from r1 again after a restart.
            Some("protocol.started" | "protocol.stopped") => self.test_events = None,
            Some("protocol.event") => {
                let Some(mut row) = project(&frame["data"]) else { return };
                journal.tail += 1;
                row["seq"] = json!(journal.tail);
                row["unix_ms"] = json!(now());
                if journal.rows.len() == CAPACITY {
                    journal.rows.pop_front();
                }
                journal.rows.push_back(row);
            }
            _ => {}
        }
    }

    pub(super) fn read_test_events(&mut self, args: &Value, busy: bool) -> Result<Value, &'static str> {
        let cursor = args["cursor"].as_str().filter(|s| s.len() <= 57)
            .ok_or("invalid_test_cursor")?;
        let gap = || json!({"schema":1, "gap":true, "busy":busy, "cursor":null, "more":false, "events":[]});
        let (journal, after) = if cursor.is_empty() {
            // Do not collect until the first reader explicitly marks a start.
            let j = self.test_events.get_or_insert_with(|| Journal {
                epoch: Uuid::new_v4(), tail: 0, rows: VecDeque::new(),
            });
            (&*j, j.tail)
        } else {
            let (epoch, seq) = cursor.split_once(':').ok_or("invalid_test_cursor")?;
            let epoch = Uuid::parse_str(epoch).map_err(|_| "invalid_test_cursor")?;
            let seq = seq.parse::<u64>().map_err(|_| "invalid_test_cursor")?;
            let Some(j) = &self.test_events else { return Ok(gap()) };
            if epoch != j.epoch || seq > j.tail || j.tail - seq > j.rows.len() as u64 {
                return Ok(gap());
            }
            (j, seq)
        };
        let offset = journal.rows.len() - (journal.tail - after) as usize;
        let rows: Vec<_> = journal.rows.iter().skip(offset).take(PAGE).collect();
        let next = after + rows.len() as u64;
        Ok(json!({"schema":1, "gap":false, "busy":busy, "events":rows,
                  "cursor":format!("{}:{next}", journal.epoch), "more":next < journal.tail}))
    }
}

// Project only locally generated request numbers, fixed labels and typed
// scalars. Never copy an event object, error text, paths or peer metadata.
fn project(data: &Value) -> Option<Value> {
    let request = data["id"].as_str()?.strip_prefix('r')?.parse::<u64>().ok()?;
    let kind = match data["event"].as_str()? {
        "asked" => "asked",
        "answered" => match data["how"].as_str()? {
            "accepted" => "accepted",
            "declined" => "declined",
            "left" => "left",
            "expired" => "expired",
            _ => return None,
        },
        "incoming" => "incoming",
        "stored" => "stored",
        "lost" => match data["reason"].as_str() {
            Some("cancelled") => "cancelled",
            Some("nothing arrived") => "timeout",
            Some(reason) if reason.contains("request body read timed out") => "timeout",
            _ => "lost",
        },
        _ => return None,
    };
    let mut row = json!({"request":request,"event":kind});
    match kind {
        "asked" => {
            row["total"] = json!(data["total"].as_u64());
            row["files"] = json!(data["files"].as_array().map(Vec::len));
            row["links"] = json!(data["links"].as_u64());
        }
        "incoming" => {
            row["done"] = json!(data["done"].as_u64());
            row["total"] = json!(data["total"].as_u64());
        }
        "stored" => {
            row["bytes"] = json!(data["bytes"].as_u64());
            row["receive_ms"] = json!(data["receive_ms"].as_u64());
            row["ack_sent"] = json!(data["ack_sent"].as_bool());
        }
        _ => {}
    }
    Some(row)
}

#[cfg(test)]
mod tests {
    use super::*;

    fn read(access: &mut Access, cursor: &Value) -> Value {
        access.read_test_events(&json!({"cursor":cursor}), false).unwrap()
    }

    fn emit(access: &mut Access, data: Value) {
        access.record_test_event(&json!({"protocol":"airdrop","event":"protocol.event","data":data}));
    }

    #[test]
    fn readers_are_independent_and_terminals_keep_their_request() {
        let mut a = Access::default();
        emit(&mut a, json!({"event":"asked","id":"r1"}));
        assert!(a.test_events.is_none());
        let start = read(&mut a, &json!(""));
        emit(&mut a, json!({"event":"asked","id":"r2","total":10,"files":[{"name":"private"}]}));
        let second = read(&mut a, &json!(""));
        emit(&mut a, json!({"event":"answered","id":"r2","how":"accepted"}));
        emit(&mut a, json!({"event":"asked","id":"r3","sender":"private"}));
        emit(&mut a, json!({"event":"lost","id":"r3","reason":"private"}));
        emit(&mut a, json!({"event":"stored","id":"r2","bytes":10,"receive_ms":9,"ack_sent":false,
                            "names":["private"],"peer":"private","address":"private"}));
        let page = read(&mut a, &start["cursor"]);
        assert_eq!(page, read(&mut a, &start["cursor"]));
        assert_eq!(page["events"][0]["files"], 1);
        assert_eq!(page["events"][3]["request"], 3);
        assert_eq!(page["events"][3]["event"], "lost");
        let saved = &page["events"][4];
        assert_eq!(saved["request"], 2);
        assert_eq!(saved["bytes"], 10);
        assert_eq!(saved["receive_ms"], 9);
        assert_eq!(saved["ack_sent"], false);
        assert!(!page.to_string().contains("private"));
        assert_eq!(read(&mut a, &second["cursor"])["events"][0]["seq"], 2);
        assert_eq!(read(&mut a, &page["cursor"])["events"], json!([]));
    }

    #[test]
    fn progress_pages_and_gaps_are_explicit() {
        let mut a = Access::default();
        let start = read(&mut a, &json!(""));
        for n in 0..CAPACITY {
            emit(&mut a, json!({"event":"incoming","id":"r4","done":n}));
        }
        let first = read(&mut a, &start["cursor"]);
        assert_eq!(first["more"], true);
        assert_eq!(first["events"].as_array().unwrap().len(), PAGE);
        emit(&mut a, json!({"event":"stored","id":"r4"}));
        let stale = read(&mut a, &start["cursor"]);
        assert_eq!(stale["gap"], true);
        assert!(stale["cursor"].is_null());
        let mut page = first;
        let mut seen = PAGE;
        while page["more"] == true {
            page = read(&mut a, &page["cursor"]);
            for row in page["events"].as_array().unwrap() {
                seen += 1;
                assert_eq!(row["seq"], seen as u64);
            }
        }
        assert_eq!(seen, CAPACITY + 1);
        assert_eq!(page["events"][0]["event"], "stored");
        assert!(page["events"][0]["receive_ms"].is_null());
        assert!((page.to_string().len() as u64) < nekodrop_mcp::LIMIT);
    }

    #[test]
    fn reject_bad_cursors_and_invalidate_on_restart_and_revoke() {
        let mut a = Access::default();
        for cursor in [json!(null), json!(42), json!("bad"), json!("x".repeat(58))] {
            assert!(a.read_test_events(&json!({"cursor":cursor}), false).is_err());
        }
        let start = read(&mut a, &json!(""));
        a.record_test_event(&json!({"protocol":"localsend","event":"protocol.started"}));
        assert_eq!(read(&mut a, &start["cursor"])["gap"], false);
        a.record_test_event(&json!({"protocol":"airdrop","event":"protocol.stopped"}));
        let new = read(&mut a, &json!(""));
        assert_eq!(read(&mut a, &start["cursor"])["gap"], true);
        a.configure(&mut Default::default(), false, false);
        assert_eq!(read(&mut a, &new["cursor"])["gap"], true);
    }

    #[test]
    fn reject_untrusted_fields() {
        assert!(project(&json!({"event":"stored","id":"private"})).is_none());
        assert!(project(&json!({"event":"answered","id":"r1","how":"private"})).is_none());
        let row = project(&json!({"event":"stored","id":"r1","bytes":"private","ack_sent":"private"})).unwrap();
        assert!(!row.to_string().contains("private"));
        assert_eq!(project(&json!({"event":"lost","id":"r2","reason":"cancelled"})).unwrap()["event"], "cancelled");
        assert_eq!(project(&json!({"event":"lost","id":"r2","reason":"request body read timed out"})).unwrap()["event"], "timeout");
    }
}

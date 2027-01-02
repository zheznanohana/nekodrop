// SPDX-License-Identifier: GPL-2.0-only
//! One pull subscription keeps 506/507 in Windows' event queue while the
//! worker is busy. Only the worker touches the handles or the supervisor.
use std::io;
use std::ptr::null;
use std::time::{Duration, Instant, SystemTime, UNIX_EPOCH};
use windows_sys::core::{w, PCWSTR};
use windows_sys::Win32::Foundation::{
    CloseHandle, ERROR_NO_MORE_ITEMS, HANDLE, WAIT_OBJECT_0, WAIT_TIMEOUT,
};
use windows_sys::Win32::System::EventLog::*;
use windows_sys::Win32::System::Threading::{CreateEventW, WaitForSingleObject};

const FILTER: PCWSTR = w!("*[System[Provider[@Name='Microsoft-Windows-Kernel-Power'] and (EventID=506 or EventID=507)]]");

struct Event(EVT_HANDLE);
struct Signal(HANDLE);

impl Drop for Event {
    fn drop(&mut self) {
        unsafe { EvtClose(self.0); }
    }
}

impl Drop for Signal {
    fn drop(&mut self) {
        unsafe { CloseHandle(self.0); }
    }
}

impl Event {
    fn new(handle: EVT_HANDLE) -> io::Result<Self> {
        if handle == 0 { Err(io::Error::last_os_error()) } else { Ok(Self(handle)) }
    }

    fn next(&self) -> io::Result<Option<Event>> {
        let (mut event, mut count) = (0, 0);
        if unsafe { EvtNext(self.0, 1, &mut event, 25, 0, &mut count) } == 0 {
            let e = io::Error::last_os_error();
            return match e.raw_os_error().map(|code| code as u32) {
                Some(ERROR_NO_MORE_ITEMS) => Ok(None),
                _ => Err(e),
            };
        }
        Self::new(event).map(Some)
    }

    fn read(&self, context: &Event) -> io::Result<(u64, bool, SystemTime)> {
        // System properties only. Fail closed on oversized or malformed events.
        let mut values: [EVT_VARIANT; 256] = unsafe { std::mem::zeroed() };
        let (mut used, mut count) = (0, 0);
        if unsafe {
            EvtRender(context.0, self.0, EvtRenderEventValues,
                std::mem::size_of_val(&values) as u32, values.as_mut_ptr().cast(),
                &mut used, &mut count)
        } == 0 {
            return Err(io::Error::last_os_error());
        }
        let id = values[EvtSystemEventID as usize];
        let record = values[EvtSystemEventRecordId as usize];
        let time = values[EvtSystemTimeCreated as usize];
        if count <= EvtSystemEventRecordId as u32 || id.Type != EvtVarTypeUInt16 as u32
            || record.Type != EvtVarTypeUInt64 as u32 || time.Type != EvtVarTypeFileTime as u32
        {
            return Err(io::ErrorKind::InvalidData.into());
        }
        // Read only the union fields whose types were verified above.
        let (id, record, ticks) = unsafe {
            (id.Anonymous.UInt16Val, record.Anonymous.UInt64Val, time.Anonymous.FileTimeVal)
        };
        if !matches!(id, 506 | 507) {
            return Err(io::ErrorKind::InvalidData.into());
        }
        let created = file_time(ticks).ok_or(io::ErrorKind::InvalidData)?;
        Ok((record, id == 506, created))
    }
}

pub(super) fn file_time(ticks: u64) -> Option<SystemTime> {
    let unix = ticks.checked_sub(116_444_736_000_000_000)?;
    UNIX_EPOCH.checked_add(Duration::new(unix / 10_000_000, (unix % 10_000_000 * 100) as u32))
}

// A clock adjustment can make a valid event appear to come from the future.
// Invalidate the pair, not the subscription. Moving a 507 to "now" could
// incorrectly include a radio failure that actually happened after resume.
fn transition(entering: bool, created: SystemTime, wall: SystemTime, now: Instant) -> Option<(bool, Instant)> {
    let age = wall.duration_since(created).ok()?;
    Some((entering, now.checked_sub(age)?))
}

pub(super) struct Monitor {
    // Drop subscription before closing its signal.
    subscription: Event,
    signal: Signal,
    context: Event,
    last_record: u64,
}

impl Monitor {
    pub fn new() -> io::Result<Self> {
        Self::subscribe(EvtSubscribeToFutureEvents)
    }

    fn subscribe(origin: u32) -> io::Result<Self> {
        // Start signaled to drain the initial result set. Auto-reset before
        // draining so a concurrent arrival signals the next pass as well.
        let signal = unsafe { CreateEventW(null(), 0, 1, null()) };
        if signal.is_null() {
            return Err(io::Error::last_os_error());
        }
        let signal = Signal(signal);
        let context = Event::new(unsafe { EvtCreateRenderContext(0, null(), EvtRenderContextSystem) })?;
        let subscription = Event::new(unsafe {
            EvtSubscribe(0, signal.0, w!("System"), FILTER, 0, null(), None,
                origin | EvtSubscribeStrict)
        })?;
        Ok(Self { subscription, signal, context, last_record: 0 })
    }

    pub fn drain(&mut self, deliver: impl FnMut(Option<(bool, Instant)>)) -> io::Result<()> {
        self.drain_batch(64, deliver)
    }

    fn drain_batch(&mut self, limit: usize, mut deliver: impl FnMut(Option<(bool, Instant)>)) -> io::Result<()> {
        match unsafe { WaitForSingleObject(self.signal.0, 0) } {
            WAIT_TIMEOUT => return Ok(()),
            WAIT_OBJECT_0 => {}
            _ => return Err(io::Error::last_os_error()),
        }
        // Bound work on a corrupt or flooded log. The caller invalidates the
        // whole pending cycle on any error before it can tick the radio.
        for _ in 0..limit {
            let Some(event) = self.subscription.next()? else { return Ok(()) };
            let (record, entering, created) = event.read(&self.context)?;
            if record < self.last_record {
                return Err(io::ErrorKind::InvalidData.into());
            }
            if record != self.last_record {
                self.last_record = record;
                deliver(transition(entering, created, SystemTime::now(), Instant::now()));
            }
        }
        // Exactly limit entries is a complete batch if the queue is empty.
        match self.subscription.next()? {
            None => Ok(()),
            Some(_) => Err(io::ErrorKind::InvalidData.into()),
        }
    }
}

#[test]
fn standby_clock_rollback_invalidates_only_the_ambiguous_transition() {
    let now = Instant::now();
    let wall = SystemTime::now();
    let skew = Duration::from_millis(50);
    assert_eq!(transition(false, wall + skew, wall, now), None);
    assert_eq!(transition(true, wall, wall, now), Some((true, now)));
    assert_eq!(transition(false, wall, wall + skew, now + skew), Some((false, now)));
}

#[test]
#[ignore = "requires System log access and a recorded Modern Standby cycle"]
fn standby_reads_recorded_power_events_in_order() {
    // Exercise both the live subscription and historical replay without
    // delivering any of these events to the actual radio.
    Monitor::new().unwrap().drain_batch(0, |_| unreachable!()).unwrap();
    let mut monitor = Monitor::subscribe(EvtSubscribeStartAtOldestRecord).unwrap();
    let mut events = Vec::new();
    monitor.drain_batch(8192, |event| events.push(event.unwrap())).unwrap();
    assert!(events.windows(2).any(|w| w[0].0 && !w[1].0 && w[0].1 <= w[1].1));
    let count = events.len();
    eprintln!("Replayed {count} Windows power records");
    monitor.drain(|event| events.push(event.unwrap())).unwrap();
    assert_eq!(events.len(), count);
}

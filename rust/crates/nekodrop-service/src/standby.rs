// SPDX-License-Identifier: GPL-2.0-only
//! S0 can keep the service running without SCM suspend/resume or a long tick gap.
//! Observe future Kernel-Power transitions only. Never restart a healthy radio
//! just because a Modern Standby session ended.
use std::sync::atomic::{AtomicU8, Ordering};
use windows_sys::core::{w, PCWSTR};
use windows_sys::Win32::System::EventLog::*;

const ENTER: u8 = 1;
const EXIT: u8 = 2;
// One service worker per process. A late callback never touches a freed worker.
static CHANGE: AtomicU8 = AtomicU8::new(0);

unsafe extern "system" fn notify(
    action: EVT_SUBSCRIBE_NOTIFY_ACTION,
    context: *const std::ffi::c_void,
    _: EVT_HANDLE,
) -> u32 {
    if action == EvtSubscribeActionDeliver {
        CHANGE.store(context as u8, Ordering::Relaxed);
    }
    0
}

struct Subscription(EVT_HANDLE);

impl Subscription {
    fn open(query: PCWSTR, change: u8) -> std::io::Result<Self> {
        // The context is an integer tag, never dereferenced. Windows owns
        // the delivered event handle for the duration of the callback.
        let handle = unsafe {
            EvtSubscribe(
                0, std::ptr::null_mut(), w!("System"), query, 0,
                change as *const _, Some(notify), EvtSubscribeToFutureEvents,
            )
        };
        if handle == 0 {
            return Err(std::io::Error::last_os_error());
        }
        Ok(Self(handle))
    }
}

impl Drop for Subscription {
    fn drop(&mut self) {
        unsafe { EvtClose(self.0); }
    }
}

pub(super) struct Monitor(Subscription, Subscription);

impl Monitor {
    pub fn new() -> std::io::Result<Self> {
        CHANGE.store(0, Ordering::Relaxed);
        Ok(Self(
            Subscription::open(w!("*[System[Provider[@Name='Microsoft-Windows-Kernel-Power'] and EventID=506]]"), ENTER)?,
            Subscription::open(w!("*[System[Provider[@Name='Microsoft-Windows-Kernel-Power'] and EventID=507]]"), EXIT)?,
        ))
    }

    pub fn take(&self) -> Option<bool> {
        match CHANGE.swap(0, Ordering::Relaxed) {
            ENTER => Some(true),
            EXIT => Some(false),
            _ => None,
        }
    }
}

#[test]
#[ignore = "requires access to the Windows System event log"]
fn standby_subscriptions_open_and_close() {
    drop(Monitor::new().unwrap());
}

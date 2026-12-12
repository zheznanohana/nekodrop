// SPDX-License-Identifier: GPL-2.0-only
use super::*;
use protocol::LinkKey;
pub fn run() -> Result<()> {
    for accept in [true, false] {
        let temp = tempfile::tempdir()?;
        let paths = [temp.path().join("测试.txt"), temp.path().join("empty.bin")];
        let data = vec![0x17; 1024 * 1024 + 1];
        fs::write(&paths[0], &data)?;
        fs::write(&paths[1], [])?;
        let dest = temp.path().join("received");
        let sender = LinkKey::generate();
        let receiver = LinkKey::generate();
        let session = sender.agree(&receiver.state(false)?)?;
        let init = sender.init(&session, "设备", paths.len(), lan::mime(&paths))?;
        let peer = receiver.agree(&init)?;
        let listener = TcpListener::bind(("127.0.0.1", 0))?;
        let std::net::SocketAddr::V4(addr) = listener.local_addr()? else {
            unreachable!()
        };
        let offer = session.offer(addr);
        let address = SocketAddrV4::new(
            peer.decrypt(&offer["ip"])?.parse()?,
            peer.decrypt(&offer["port"])?.parse()?,
        );
        let name = peer.decrypt(&init["device_name"])?;
        let tx = thread::spawn(move || {
            lan::serve(
                listener,
                &Job {
                    quiet: true,
                    ..Default::default()
                },
                "设备",
                &paths,
                &AtomicBool::new(false),
            )
        });
        let job = Job {
            quiet: true,
            answer: Mutex::new(Some(accept)),
            ..Default::default()
        };
        let result = lan::receive(address, &job, &name, &dest)?;
        assert_eq!(result, accept);
        assert_eq!(
            tx.join().map_err(|_| "sender panic")??,
            if accept { "sent" } else { "declined" }
        );
        if accept {
            assert_eq!(fs::read(dest.join("测试.txt"))?, data);
            assert_eq!(fs::metadata(dest.join("empty.bin"))?.len(), 0)
        } else {
            assert!(!dest.exists())
        }
    }
    Ok(())
}
#[cfg(test)]
#[test]
fn v2_accept_and_decline() {
    run().unwrap()
}

// A separate debug-only loopback peer for scripts/test-mta-interop.py.
// The production worker never accepts LAN routes or consent from test flags.
#[cfg(debug_assertions)]
pub fn interop()->Result<()>{
 let mut args=std::env::args().skip(1);
 let send=args.next().ok_or("missing role")?=="send";
 let accept=args.next().ok_or("missing policy")?=="accept";
 let folder=PathBuf::from(args.next().ok_or("missing folder")?);
 let key=LinkKey::generate();
 let line=||->Result<serde_json::Value>{
 let mut s=String::new();io::stdin().read_line(&mut s)?;
 Ok(serde_json::from_str(&s)?)
 };
 let job=Job{quiet:true,answer:Mutex::new(Some(accept)),..Default::default()};
 if send{
 let session=key.agree(&line()?)?;
 let paths:Vec<PathBuf>=args.map(PathBuf::from).collect();
 let listener=TcpListener::bind(("127.0.0.1",0))?;
 let std::net::SocketAddr::V4(addr)=listener.local_addr()? else {unreachable!()};
 println!("{}",key.init(&session,"电脑",paths.len(),lan::mime(&paths))?);
 println!("{}",session.offer(addr));
 let result=lan::serve(listener,&job,"电脑",&paths,&AtomicBool::new(false))?;
 assert_eq!(result,if accept{"sent"}else{"declined"});
 }else{
 println!("{}",key.state(false)?);
 let init=line()?;let session=key.agree(&init)?;
 let name=session.decrypt(&init["device_name"])?;
 assert_eq!(name,"手机");
 let offer=line()?;
 assert_eq!(session.decrypt(&offer["ip"])?,"127.0.0.1");
 let addr=SocketAddrV4::new(Ipv4Addr::LOCALHOST,session.decrypt(&offer["port"])?.parse()?);
 assert_eq!(lan::receive(addr,&job,&name,&folder)?,accept);
 }
 Ok(())
}

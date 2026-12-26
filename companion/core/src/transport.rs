//! How a request reaches the mod. One connection per request: the mod serves one client at a time and the MCP
//! server needs its turn too.

use crate::protocol::LinkError;
use serde_json::Value;
use std::future::Future;
use std::pin::Pin;
use std::time::Duration;

pub type Reply<'a> = Pin<Box<dyn Future<Output = Result<Value, LinkError>> + Send + 'a>>;

#[derive(Debug, Clone, Copy)]
pub struct Patience {
    /// For the turn of this app when another program talks to the mod.
    pub connect: Duration,
    /// For the answer. Never sent twice: `add_ped` twice is two people.
    pub answer: Duration,
}

impl Patience {
    pub const POLL: Self = Self { connect: Duration::from_millis(350), answer: Duration::from_secs(4) };
    pub const COMMAND: Self = Self { connect: Duration::from_millis(2500), answer: Duration::from_secs(8) };
    /// The mod waits up to 15 s for the picture and then for its files.
    pub const CAPTURE: Self = Self { connect: Duration::from_millis(2500), answer: Duration::from_secs(40) };
}

pub trait Transport: Send + Sync {
    fn call<'a>(&'a self, cmd: &'a str, args: Value, patience: Patience) -> Reply<'a>;
}

/// No way to the mod: macOS, Linux.
pub struct Offline;

impl Transport for Offline {
    fn call<'a>(&'a self, _: &'a str, _: Value, _: Patience) -> Reply<'a> {
        Box::pin(async { Err(LinkError::Offline) })
    }
}

/// The transport of this system. `SHUTTERSIX_MCP_PIPE` gives another pipe name, as for the MCP server.
pub fn system() -> Box<dyn Transport> {
    #[cfg(windows)]
    {
        let name = std::env::var("SHUTTERSIX_MCP_PIPE").ok().filter(|n| !n.is_empty());
        Box::new(pipe::NamedPipe::new(name.unwrap_or_else(|| pipe::DEFAULT_NAME.into())))
    }
    #[cfg(not(windows))]
    Box::new(Offline)
}

#[cfg(windows)]
pub mod pipe {
    use super::*;
    use crate::protocol::{parse_reply, request_line, MAX_REPLY};
    use std::sync::atomic::{AtomicU64, Ordering};
    use tokio::io::{AsyncReadExt, AsyncWriteExt};
    use tokio::net::windows::named_pipe::{ClientOptions, NamedPipeClient};
    use tokio::time::{sleep, timeout, Instant};

    pub const DEFAULT_NAME: &str = r"\\.\pipe\ShutterSix_MCP_v1";
    const ERROR_FILE_NOT_FOUND: i32 = 2;
    const ERROR_PIPE_BUSY: i32 = 231;

    pub struct NamedPipe {
        name: String,
        next_id: AtomicU64,
        turn: tokio::sync::Mutex<()>, // the requests of this app wait for each other here, not on the pipe
    }

    impl NamedPipe {
        pub fn new(name: String) -> Self {
            Self { name, next_id: AtomicU64::new(1), turn: tokio::sync::Mutex::new(()) }
        }

        async fn open(&self, patience: Duration) -> Result<NamedPipeClient, LinkError> {
            let start = Instant::now();
            loop {
                let waited = start.elapsed();
                match ClientOptions::new().open(&self.name) {
                    Ok(pipe) => return Ok(pipe),
                    Err(e) if e.raw_os_error() == Some(ERROR_PIPE_BUSY) => {
                        if waited >= patience {
                            return Err(LinkError::Busy);
                        }
                        sleep(Duration::from_millis(25)).await;
                    }
                    Err(e) if e.raw_os_error() == Some(ERROR_FILE_NOT_FOUND) => {
                        // The pipe can be absent for an instant between two clients.
                        if waited >= Duration::from_millis(150) {
                            return Err(LinkError::Offline);
                        }
                        sleep(Duration::from_millis(15)).await;
                    }
                    Err(e) => return Err(LinkError::Broken(e.to_string())),
                }
            }
        }

        async fn exchange(&self, cmd: &str, args: Value, patience: Patience) -> Result<Value, LinkError> {
            let _turn = self.turn.lock().await;
            let id = self.next_id.fetch_add(1, Ordering::Relaxed);
            let line = request_line(id, cmd, &args)?;
            let mut pipe = self.open(patience.connect).await?;
            let talk = async {
                pipe.write_all(line.as_bytes()).await.map_err(|e| LinkError::Broken(e.to_string()))?;
                let mut reply = Vec::with_capacity(8192);
                let mut chunk = [0u8; 8192];
                loop {
                    let n = pipe.read(&mut chunk).await.map_err(|e| LinkError::Broken(e.to_string()))?;
                    if n == 0 {
                        return Err(LinkError::Broken("the mod hung up before it answered".into()));
                    }
                    if let Some(end) = chunk[..n].iter().position(|b| *b == b'\n') {
                        reply.extend_from_slice(&chunk[..end]);
                        return parse_reply(id, &reply);
                    }
                    reply.extend_from_slice(&chunk[..n]);
                    if reply.len() > MAX_REPLY {
                        return Err(LinkError::Broken("answer too long".into()));
                    }
                }
            };
            timeout(patience.answer, talk).await.unwrap_or(Err(LinkError::Timeout))
        }
    }

    impl Transport for NamedPipe {
        fn call<'a>(&'a self, cmd: &'a str, args: Value, patience: Patience) -> Reply<'a> {
            Box::pin(self.exchange(cmd, args, patience))
        }
    }
}

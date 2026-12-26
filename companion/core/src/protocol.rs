//! The line protocol of the mod: one JSON object per line in each direction (src/mcp/mcp_bridge.cpp).

use serde_json::{json, Value};
use std::fmt;

/// The mod closes the connection above 1 MiB. No request of this app comes near it.
pub const MAX_REQUEST: usize = 256 * 1024;
pub const MAX_REPLY: usize = 4 * 1024 * 1024;

#[derive(Debug, Clone, PartialEq)]
pub enum LinkError {
    /// Nobody listens: the game is closed or the bridge is off.
    Offline,
    /// The mod serves one program at a time and another one has its attention.
    Busy,
    /// The mod took the request and did not answer in time.
    Timeout,
    /// The connection broke or the answer makes no sense.
    Broken(String),
    /// The mod answered no, in its own words.
    Refused(String),
}

impl LinkError {
    /// Short word for the page, which has the sentence in the language of the user.
    pub fn code(&self) -> &'static str {
        match self {
            LinkError::Offline => "offline",
            LinkError::Busy => "busy",
            LinkError::Timeout => "timeout",
            LinkError::Broken(_) => "broken",
            LinkError::Refused(_) => "refused",
        }
    }
}

impl fmt::Display for LinkError {
    fn fmt(&self, f: &mut fmt::Formatter<'_>) -> fmt::Result {
        match self {
            LinkError::Broken(why) | LinkError::Refused(why) => write!(f, "{}: {why}", self.code()),
            _ => f.write_str(self.code()),
        }
    }
}

pub fn request_line(id: u64, cmd: &str, args: &Value) -> Result<String, LinkError> {
    let line = json!({ "id": id, "cmd": cmd, "args": args }).to_string();
    if line.len() > MAX_REQUEST {
        return Err(LinkError::Broken("request too long".into()));
    }
    Ok(line + "\n") // serde_json escapes every control character, so there is one newline only
}

/// The `data` of a reply line, or why there is none.
pub fn parse_reply(id: u64, line: &[u8]) -> Result<Value, LinkError> {
    let mut reply: Value =
        serde_json::from_slice(line).map_err(|e| LinkError::Broken(format!("not JSON: {e}")))?;
    if !reply.is_object() {
        return Err(LinkError::Broken("not a JSON object".into()));
    }
    if reply.get("id").is_some_and(|got| got.as_u64() != Some(id)) {
        return Err(LinkError::Broken("answer to another request".into()));
    }
    let data = reply["data"].take();
    if reply["ok"].as_bool() == Some(true) {
        return Ok(data);
    }
    // request_preview and capture_raw put the reason inside `data`.
    let why = [&reply["error"], &data["error"]].into_iter().find_map(Value::as_str);
    Err(LinkError::Refused(why.unwrap_or("no reason given").chars().take(300).collect()))
}

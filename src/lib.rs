//! pstcore — Parser-Core crate (technical-design §3.1, §5.1).
//! Modules are added as FEAT-001 tasks land: `open` (open path, §3.1/§5.1)
//! and `index` (folder store, §3.3/§4) exist; the header and structure stages
//! of the open path land in T3/T4.

pub mod abi;
pub mod index;
pub mod open;

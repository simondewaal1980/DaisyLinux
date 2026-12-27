use crate::models::{AudioClip, NavNode, Phrase, PlaybackPosition};

pub fn known_clip_duration(clip: &AudioClip) -> f64 {
    if !clip.playable {
        return 0.0;
    }
    match clip.end {
        Some(end) => (end - clip.begin).max(0.0),
        None => 0.0,
    }
}

pub fn phrase_has_playable_audio(phrase: &Phrase) -> bool {
    phrase.clips.iter().any(|c| c.playable)
}

pub fn phrase_is_navigable(phrase: &Phrase) -> bool {
    phrase.has_text() || phrase_has_playable_audio(phrase)
}

pub fn phrase_duration(phrase: &Phrase) -> f64 {
    phrase.clips.iter().map(known_clip_duration).sum()
}

pub fn phrase_start_time(phrases: &[Phrase], phrase_index: i32) -> f64 {
    let end = phrase_index.clamp(0, phrases.len() as i32) as usize;
    phrases[..end].iter().map(phrase_duration).sum()
}

pub fn total_known_duration(phrases: &[Phrase]) -> f64 {
    phrases.iter().map(phrase_duration).sum()
}

pub fn global_time_for_position(phrases: &[Phrase], pos: &PlaybackPosition) -> f64 {
    if phrases.is_empty() {
        return 0.0;
    }
    let pi = pos.phrase_index.clamp(0, phrases.len() as i32 - 1) as usize;
    let mut total = phrase_start_time(phrases, pi as i32);
    let p = &phrases[pi];
    let ci = pos.clip_index.max(0) as usize;
    for c in p.clips.iter().take(ci.min(p.clips.len())) {
        total += known_clip_duration(c);
    }
    if pos.clip_index >= 0 && (ci) < p.clips.len() {
        let max_dur = known_clip_duration(&p.clips[ci]);
        total += if max_dur > 0.0 {
            pos.offset_seconds.clamp(0.0, max_dur)
        } else {
            pos.offset_seconds.max(0.0)
        };
    }
    total
}

pub fn start_position_for_phrase(phrases: &[Phrase], phrase_index: i32) -> PlaybackPosition {
    let mut pos = PlaybackPosition::default();
    pos.phrase_index = phrase_index.clamp(0, (phrases.len() as i32 - 1).max(0));
    if (pos.phrase_index as usize) < phrases.len() {
        let p = &phrases[pos.phrase_index as usize];
        for (i, c) in p.clips.iter().enumerate() {
            if c.playable {
                pos.clip_index = i as i32;
                break;
            }
        }
    }
    pos
}

pub fn next_playable_phrase(phrases: &[Phrase], from_phrase: i32, direction: i32) -> i32 {
    if phrases.is_empty() || direction == 0 {
        return -1;
    }
    let step = if direction > 0 { 1 } else { -1 };
    let mut i = from_phrase + step;
    while i >= 0 && (i as usize) < phrases.len() {
        if phrase_has_playable_audio(&phrases[i as usize]) {
            return i;
        }
        i += step;
    }
    -1
}

pub fn next_navigable_phrase(phrases: &[Phrase], from_phrase: i32, direction: i32) -> i32 {
    if phrases.is_empty() || direction == 0 {
        return -1;
    }
    let step = if direction > 0 { 1 } else { -1 };
    let mut i = from_phrase + step;
    while i >= 0 && (i as usize) < phrases.len() {
        if phrase_is_navigable(&phrases[i as usize]) {
            return i;
        }
        i += step;
    }
    -1
}

pub fn first_playable_phrase(phrases: &[Phrase]) -> i32 {
    phrases
        .iter()
        .position(phrase_has_playable_audio)
        .map(|i| i as i32)
        .unwrap_or(-1)
}

pub fn last_playable_phrase(phrases: &[Phrase]) -> i32 {
    phrases
        .iter()
        .rposition(phrase_has_playable_audio)
        .map(|i| i as i32)
        .unwrap_or(-1)
}

pub fn first_navigable_phrase(phrases: &[Phrase]) -> i32 {
    phrases
        .iter()
        .position(phrase_is_navigable)
        .map(|i| i as i32)
        .unwrap_or(-1)
}

pub fn position_for_time(phrases: &[Phrase], seconds: f64) -> PlaybackPosition {
    let mut pos = PlaybackPosition::default();
    if phrases.is_empty() {
        return pos;
    }
    let mut remaining = seconds.max(0.0);
    for (i, p) in phrases.iter().enumerate() {
        let phr_dur = phrase_duration(p);
        if remaining <= phr_dur + 1e-6 && phr_dur > 0.0 {
            pos.phrase_index = i as i32;
            let mut rem = remaining;
            for (ci, c) in p.clips.iter().enumerate() {
                if !c.playable {
                    continue;
                }
                let d = known_clip_duration(c);
                if d <= 0.0 || rem <= d + 1e-6 {
                    pos.clip_index = ci as i32;
                    pos.offset_seconds = rem.clamp(0.0, if d > 0.0 { d } else { rem });
                    return pos;
                }
                rem -= d;
            }
            pos.clip_index = 0;
            pos.offset_seconds = 0.0;
            return pos;
        }
        remaining -= phr_dur;
    }
    let mut last = last_playable_phrase(phrases);
    if last < 0 {
        last = phrases.len() as i32 - 1;
    }
    start_position_for_phrase(phrases, last)
}

pub fn next_heading_phrase(
    nav_nodes: &[NavNode],
    current_phrase: i32,
    direction: i32,
    same_or_higher_only: bool,
) -> i32 {
    if direction == 0 {
        return -1;
    }
    let mut current_heading_level = 0;
    if same_or_higher_only {
        let mut best_phrase = -1;
        for n in nav_nodes {
            if !n.is_heading() || !n.local || n.phrase_index < 0 {
                continue;
            }
            if n.phrase_index <= current_phrase && n.phrase_index >= best_phrase {
                best_phrase = n.phrase_index;
                current_heading_level = if n.heading_level > 0 {
                    n.heading_level
                } else {
                    n.level
                };
            }
        }
        if current_heading_level <= 0 {
            current_heading_level = 1;
        }
    }
    if direction > 0 {
        let mut best = -1;
        let mut best_phrase = i32::MAX;
        for n in nav_nodes {
            if !n.is_heading() || !n.local || n.phrase_index < 0 {
                continue;
            }
            if n.phrase_index <= current_phrase {
                continue;
            }
            let lvl = if n.heading_level > 0 {
                n.heading_level
            } else {
                n.level
            };
            if same_or_higher_only && lvl > current_heading_level {
                continue;
            }
            if n.phrase_index < best_phrase {
                best_phrase = n.phrase_index;
                best = n.phrase_index;
            }
        }
        return best;
    }
    let mut best = -1;
    let mut best_phrase = -1;
    for n in nav_nodes {
        if !n.is_heading() || !n.local || n.phrase_index < 0 {
            continue;
        }
        if n.phrase_index >= current_phrase {
            continue;
        }
        let lvl = if n.heading_level > 0 {
            n.heading_level
        } else {
            n.level
        };
        if same_or_higher_only && lvl > current_heading_level {
            continue;
        }
        if n.phrase_index > best_phrase {
            best_phrase = n.phrase_index;
            best = n.phrase_index;
        }
    }
    best
}

pub fn next_page_phrase(nav_nodes: &[NavNode], current_phrase: i32, direction: i32) -> i32 {
    if direction == 0 {
        return -1;
    }
    if direction > 0 {
        let mut best = -1;
        let mut best_phrase = i32::MAX;
        for n in nav_nodes {
            if !n.is_page() || !n.local || n.phrase_index < 0 {
                continue;
            }
            if n.phrase_index <= current_phrase {
                continue;
            }
            if n.phrase_index < best_phrase {
                best_phrase = n.phrase_index;
                best = n.phrase_index;
            }
        }
        return best;
    }
    let mut best = -1;
    let mut best_phrase = -1;
    for n in nav_nodes {
        if !n.is_page() || !n.local || n.phrase_index < 0 {
            continue;
        }
        if n.phrase_index >= current_phrase {
            continue;
        }
        if n.phrase_index > best_phrase {
            best_phrase = n.phrase_index;
            best = n.phrase_index;
        }
    }
    best
}

#[derive(Debug, Clone, Default)]
pub struct HeadingInfo {
    pub level: i32,
    pub nav_node_id: i32,
    pub label: String,
}

pub fn current_heading(nav_nodes: &[NavNode], current_phrase: i32) -> HeadingInfo {
    let mut info = HeadingInfo {
        nav_node_id: -1,
        ..Default::default()
    };
    let mut best_phrase = -1;
    for n in nav_nodes {
        if !n.is_heading() || !n.local || n.phrase_index < 0 {
            continue;
        }
        if n.phrase_index <= current_phrase && n.phrase_index >= best_phrase {
            best_phrase = n.phrase_index;
            info.level = if n.heading_level > 0 {
                n.heading_level
            } else {
                n.level
            };
            info.nav_node_id = n.id;
            info.label = n.label.clone();
        }
    }
    info
}

pub fn find_nav_node_by_label(nav_nodes: &[NavNode], label: &str) -> i32 {
    let needle = label.trim();
    if needle.is_empty() {
        return -1;
    }
    for n in nav_nodes {
        if n.label.eq_ignore_ascii_case(needle) && n.local && n.phrase_index >= 0 {
            return n.id;
        }
    }
    -1
}

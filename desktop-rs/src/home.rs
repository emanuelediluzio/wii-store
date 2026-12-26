// Shop home: games picked for you from your ratings, games your friends are playing in
// the room this computer hosts, and the best-selling titles (public vgsales figures).
use crate::browse::{self, key, Card, Source};
use crate::stats::Entry;
use std::collections::{HashMap, HashSet};

pub struct Section {
    pub title: &'static str,
    pub cards: Vec<Card>,
}

/// Catalog card for a title: exact match first, then the closest card whose name
/// contains the title or is contained in it ("Wii Sports Resort" ->
/// "Wii Sports + Wii Sports Resort"). Text in brackets ("[RMCP01]") is ignored.
pub fn find<'a>(by_title: &HashMap<String, &'a Card>, title: &str) -> Option<&'a Card> {
    let t = key(title.split(" [").next().unwrap_or(title));
    if t.len() < 3 {
        return None;
    }
    if let Some(c) = by_title.get(&t) {
        return Some(c);
    }
    if t.len() < 6 {
        return None;
    }
    by_title
        .iter()
        .filter(|(k, _)| k.len() >= 6 && (k.contains(&t) || t.contains(k.as_str())))
        .min_by_key(|(k, _)| (k.len().abs_diff(t.len()), k.as_str()))
        .map(|(_, c)| *c)
}

/// Genre and publisher of the games you rated, found in the catalogs already loaded.
fn rated_cards(rated: &[(String, Entry)], cards: &[Card]) -> Vec<(Card, u8)> {
    let mut by_title: HashMap<String, &Card> = cards.iter().map(|c| (key(&c.title), c)).collect();
    let other: Vec<Card> = [Source::Wii, Source::GameCube]
        .into_iter()
        .flat_map(browse::loaded)
        .collect();
    for c in &other {
        by_title.entry(key(&c.title)).or_insert(c);
    }
    rated
        .iter()
        .filter(|(_, e)| e.rating > 0)
        .filter_map(|(_, e)| find(&by_title, &e.title).map(|c| (c.clone(), e.rating)))
        .collect()
}

/// Content-based score: genres and publishers you rated well count up, the ones you
/// rated badly count down; sales only break ties.
pub fn for_you(cards: &[Card], stats: &[(String, Entry)], n: usize) -> Vec<Card> {
    let rated = rated_cards(stats, cards);
    if rated.is_empty() {
        return vec![];
    }
    let mut genre: HashMap<&str, f32> = HashMap::new();
    let mut publisher: HashMap<&str, f32> = HashMap::new();
    for (c, r) in &rated {
        let w = *r as f32 - 3.;
        *genre.entry(&c.genre).or_default() += w;
        *publisher.entry(&c.publisher).or_default() += w;
    }
    let seen: HashSet<String> = rated.iter().map(|(c, _)| key(&c.title)).collect();
    let mut scored: Vec<(f32, &Card)> = cards
        .iter()
        .filter(|c| !seen.contains(&key(&c.title)) && !c.genre.is_empty())
        .map(|c| {
            let g = genre.get(c.genre.as_str()).copied().unwrap_or(0.);
            let p = publisher.get(c.publisher.as_str()).copied().unwrap_or(0.);
            (g + 0.5 * p + 0.2 * (1. + c.sales).ln(), c)
        })
        .filter(|(s, _)| *s > 0.3)
        .collect();
    scored.sort_by(|a, b| b.0.total_cmp(&a.0));
    scored.into_iter().take(n).map(|(_, c)| c.clone()).collect()
}

pub fn best_sellers(cards: &[Card], skip: usize, n: usize) -> Vec<Card> {
    let mut v: Vec<&Card> = cards.iter().filter(|c| c.sales > 0.).collect();
    v.sort_by(|a, b| b.sales.total_cmp(&a.sales));
    v.into_iter().skip(skip).take(n).cloned().collect()
}

pub fn friends(cards: &[Card], plays: &[(String, u32)], n: usize) -> Vec<Card> {
    let by_title: HashMap<String, &Card> = cards.iter().map(|c| (key(&c.title), c)).collect();
    let mut out: Vec<Card> = vec![];
    for (t, _) in plays {
        if let Some(c) = find(&by_title, t) {
            if !out.iter().any(|o| o.token == c.token) {
                out.push(c.clone());
            }
        }
        if out.len() == n {
            break;
        }
    }
    out
}

pub fn sections(cards: &[Card], n: usize) -> Vec<Section> {
    let stats = crate::stats::all();
    let mut out = vec![];
    let mine = for_you(cards, &stats, n);
    if !mine.is_empty() {
        out.push(Section {
            title: "For you",
            cards: mine,
        });
    }
    let room = friends(cards, &crate::friends::plays(), n);
    if !room.is_empty() {
        out.push(Section {
            title: "Friends are playing",
            cards: room,
        });
    }
    let best = best_sellers(cards, 0, n);
    if !best.is_empty() {
        out.push(Section {
            title: "Best sellers",
            cards: best,
        });
    } else if out.is_empty() && !cards.is_empty() {
        // The metadata feed can be unavailable while the catalog still works.
        out.push(Section {
            title: "Browse games",
            cards: cards.iter().take(n).cloned().collect(),
        });
    }
    out
}

/// The two rows the Wii shows on its shop home.
pub fn wii_rows(cards: &[Card]) -> Vec<Section> {
    let mut rows = sections(cards, 5);
    if rows.len() == 1 {
        rows.push(Section {
            title: "More best sellers",
            cards: best_sellers(cards, 5, 5),
        });
    }
    rows.truncate(2);
    rows.retain(|r| !r.cards.is_empty());
    rows
}

#[cfg(test)]
mod tests {
    use super::*;
    fn card(t: &str, g: &str, p: &str, s: f32) -> Card {
        Card {
            title: t.into(),
            genre: g.into(),
            publisher: p.into(),
            sales: s,
            token: t.into(),
            ..Default::default()
        }
    }
    #[test]
    fn shop_is_browsable_without_sales_metadata() {
        let cards = [card("Wii Store Transfer Test", "", "", 0.)];
        let rows = wii_rows(&cards);
        assert_eq!(rows[0].cards[0].title, cards[0].title);
        assert!(wii_rows(&[]).is_empty());
    }
    #[test]
    fn recommends_from_ratings() {
        let cards = vec![
            card("Mario Kart Wii", "Racing", "Nintendo", 37.),
            card("Excite Truck", "Racing", "Nintendo", 1.),
            card("Wii Fit", "Sports", "Nintendo", 22.),
            card("Ghost Squad", "Shooter", "Sega", 0.3),
            card("Red Steel", "Shooter", "Ubisoft", 1.5),
        ];
        let rate = |t: &str, r| {
            (
                "RAAAAA".to_string(),
                Entry {
                    title: t.into(),
                    rating: r,
                    ..Default::default()
                },
            )
        };
        assert!(
            for_you(&cards, &[], 5).is_empty(),
            "no ratings, no suggestions"
        );
        let picks = for_you(
            &cards,
            &[rate("Mario Kart Wii", 5), rate("Ghost Squad", 1)],
            5,
        );
        assert_eq!(picks[0].title, "Excite Truck");
        assert!(
            !picks.iter().any(|c| c.title == "Mario Kart Wii"),
            "already played"
        );
        assert!(
            !picks.iter().any(|c| c.genre == "Shooter"),
            "disliked genre"
        );
        assert_eq!(best_sellers(&cards, 0, 2)[1].title, "Wii Fit");
        let room = friends(&cards, &[("wii fit".into(), 3)], 5);
        assert_eq!(room[0].title, "Wii Fit");
        let more = vec![card(
            "Wii Sports + Wii Sports Resort",
            "Sports",
            "Nintendo",
            3.,
        )];
        let resort = friends(&more, &[("Wii Sports Resort".into(), 2)], 5);
        assert_eq!(resort[0].title, "Wii Sports + Wii Sports Resort");
        let by: HashMap<String, &Card> = cards.iter().map(|c| (key(&c.title), c)).collect();
        assert_eq!(
            find(&by, "Mario Kart Wii [RMCP01]").unwrap().title,
            "Mario Kart Wii"
        );
        assert!(find(&by, "Wii").is_none(), "too short to guess");
    }
}

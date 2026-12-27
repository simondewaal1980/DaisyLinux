use std::cmp::Ordering;

fn natural_cmp_rec(a: &str, b: &str) -> Ordering {
    let ac: Vec<char> = a.chars().collect();
    let bc: Vec<char> = b.chars().collect();
    let na = ac.len();
    let nb = bc.len();
    let (mut ia, mut ib) = (0usize, 0usize);
    while ia < na && ib < nb {
        let ca = ac[ia];
        let cb = bc[ib];
        if ca.is_ascii_digit() && cb.is_ascii_digit() {
            let mut sa = ia;
            let mut sb = ib;
            while sa < na && ac[sa] == '0' {
                sa += 1;
            }
            while sb < nb && bc[sb] == '0' {
                sb += 1;
            }
            let mut ea = sa;
            let mut eb = sb;
            while ea < na && ac[ea].is_ascii_digit() {
                ea += 1;
            }
            while eb < nb && bc[eb].is_ascii_digit() {
                eb += 1;
            }
            let la = ea - sa;
            let lb = eb - sb;
            if la != lb {
                return la.cmp(&lb);
            }
            let da: String = ac[sa..ea].iter().collect();
            let db: String = bc[sb..eb].iter().collect();
            if da != db {
                return da.cmp(&db);
            }
            let za = sa - ia;
            let zb = sb - ib;
            if za != zb {
                return za.cmp(&zb);
            }
            ia = ea;
            ib = eb;
            continue;
        }
        let la = ca.to_lowercase().next().unwrap_or(ca);
        let lb = cb.to_lowercase().next().unwrap_or(cb);
        if la != lb {
            return la.cmp(&lb);
        }
        ia += 1;
        ib += 1;
    }
    if ia != na || ib != nb {
        return (na - ia).cmp(&(nb - ib));
    }
    a.cmp(b)
}

/// Case-insensitive natural comparison: chapter2.smil sorts before chapter10.smil.
pub fn natural_less(a: &str, b: &str) -> bool {
    if a == b {
        return false;
    }
    natural_cmp_rec(a, b) == Ordering::Less
}

pub fn natural_less_path(a: &str, b: &str) -> bool {
    natural_less(a, b)
}

pub fn natural_sort<T: AsRef<str>>(list: &mut [T]) {
    list.sort_by(|a, b| {
        if a.as_ref() == b.as_ref() {
            Ordering::Equal
        } else if natural_less(a.as_ref(), b.as_ref()) {
            Ordering::Less
        } else {
            Ordering::Greater
        }
    });
}

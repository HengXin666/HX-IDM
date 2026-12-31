#pragma once

#include <QByteArray>

// Kept out of tst_rss.cpp: moc does not parse this raw string.
inline const QByteArray kAtom = R"(<?xml version="1.0" encoding="utf-8"?>
<feed xmlns="http://www.w3.org/2005/Atom"><title>Atom feed</title>
  <entry><title>Episode 5</title><id>tag:x,2026:5</id><updated>2026-12-30T08:00:00Z</updated>
    <link rel="alternate" href="https://a.example/5"/>
    <link rel="enclosure" type="video/mp4" length="12345" href="https://a.example/5.mp4"/></entry>
  <entry><title>Episode 6</title><id>tag:x,2026:6</id><updated>2026-12-31T08:00:00Z</updated>
    <link href="https://a.example/6"/>
    <content type="html">grab magnet:?xt=urn:btih:FFFF&amp;dn=ep6 now</content></entry>
</feed>)";

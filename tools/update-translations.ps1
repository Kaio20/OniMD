param(
    [Parameter(Mandatory)] [string] $GermanToEnglish,
    [Parameter(Mandatory)] [string] $EnglishToGerman
)

$ErrorActionPreference = 'Stop'
$output = Join-Path $PSScriptRoot '../assets/dictionaries'
$utf8 = [Text.UTF8Encoding]::new($false)
$settings = [Xml.XmlReaderSettings]::new()
$settings.DtdProcessing = [Xml.DtdProcessing]::Ignore
$settings.XmlResolver = $null

foreach ($pair in @(@($GermanToEnglish, 'de-en'), @($EnglishToGerman, 'en-de'))) {
    $reader = [Xml.XmlReader]::Create((Resolve-Path $pair[0]).Path, $settings)
    $writer = [IO.StreamWriter]::new((Join-Path $output ($pair[1] + '.tsv')), $false, $utf8)
    try {
        $writer.WriteLine('# Adapted from WikDict / FreeDict, https://www.wikdict.com/page/download')
        $writer.WriteLine('# Wiktionary contributors via DBnary. CC BY-SA 4.0. See WikDict-NOTICE.txt.')
        $document = [Xml.XmlDocument]::new()
        $namespaces = [Xml.XmlNamespaceManager]::new($document.NameTable)
        $namespaces.AddNamespace('tei', 'http://www.tei-c.org/ns/1.0')
        while ($reader.ReadToFollowing('entry', 'http://www.tei-c.org/ns/1.0')) {
            $entry = $reader.ReadSubtree()
            try { $document.Load($entry) } finally { $entry.Dispose() }
            $translations = [Collections.Generic.HashSet[string]]::new([StringComparer]::Ordinal)
            $terms = [Collections.Generic.List[string]]::new()
            foreach ($quote in $document.SelectNodes('/tei:entry/tei:sense//tei:cit[@type="trans"]/tei:quote', $namespaces)) {
                $term = ($quote.InnerText -replace '\s+', ' ').Trim()
                if ($term -and $translations.Add($term)) { $terms.Add($term) }
            }
            if ($terms.Count -eq 0) { continue }
            $values = [string]::Join([char]9, $terms)
            foreach ($orth in $document.SelectNodes('/tei:entry/tei:form[not(@type="infl")]/tei:orth', $namespaces)) {
                $word = ($orth.InnerText -replace '\s+', ' ').Trim()
                if ($word) { $writer.WriteLine($word + [char]9 + $values) }
            }
        }
    } finally {
        $writer.Dispose()
        $reader.Dispose()
    }
}

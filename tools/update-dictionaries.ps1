param(
    [Parameter(Mandatory)] [string] $WordNetZip,
    [Parameter(Mandatory)] [string] $OpenThesaurusZip
)

$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.IO.Compression.FileSystem
$output = Join-Path $PSScriptRoot '../assets/dictionaries'
$utf8 = [System.Text.UTF8Encoding]::new($false)
$wordNet = [IO.Compression.ZipFile]::OpenRead((Resolve-Path $WordNetZip).Path)
$thesaurus = [IO.Compression.ZipFile]::OpenRead((Resolve-Path $OpenThesaurusZip).Path)

function Copy-License($entry, $name) {
    $stream = $entry.Open()
    try {
        $file = [IO.File]::Create((Join-Path $output $name))
        try { $stream.CopyTo($file) } finally { $file.Dispose() }
    } finally { $stream.Dispose() }
}

try {
    Copy-License $wordNet.GetEntry('wordnet/LICENSE') 'WordNet-LICENSE.txt'
    Copy-License $thesaurus.GetEntry('LICENSE.txt') 'OpenThesaurus-LICENSE.txt'
    $english = [IO.StreamWriter]::new((Join-Path $output 'en.tsv'), $false, $utf8)
    try {
        $english.WriteLine('# WordNet 3.0, Copyright 2006 by Princeton University. See WordNet-LICENSE.txt.')
        $english.WriteLine('# Adapted for OniMD: UTF-8 groups, adjective similarity links and tagged word frequencies.')
        foreach ($part in 'noun', 'verb', 'adj', 'adv') {
            $adjectives = @{}
            $similar = [Collections.Generic.List[object]]::new()
            $inputData = [IO.StreamReader]::new($wordNet.GetEntry("wordnet/data.$part").Open())
            try {
                while ($null -ne ($line = $inputData.ReadLine())) {
                    if ($line -notmatch '^\d{8} ') { continue }
                    $fields = $line.Split(' ')
                    $count = [Convert]::ToInt32($fields[3], 16)
                    $words = for ($index = 0; $index -lt $count; $index++) {
                        $fields[4 + $index * 2] -replace '\((a|p|ip)\)$' -replace '_', ' '
                    }
                    $english.WriteLine(($words -join "`t"))
                    if ($part -eq 'adj') {
                        $offset = $fields[0]
                        $adjectives[$offset] = $words
                        $pointerCount = 4 + $count * 2
                        for ($pointer = 0; $pointer -lt [int]$fields[$pointerCount]; $pointer++) {
                            $index = $pointerCount + 1 + $pointer * 4
                            if ($fields[$index] -eq '&' -and [int]$offset -lt [int]$fields[$index + 1]) {
                                $similar.Add(@($offset, $fields[$index + 1]))
                            }
                        }
                    }
                }
            } finally { $inputData.Dispose() }
            foreach ($pair in $similar) {
                $english.WriteLine(((@($adjectives[$pair[0]]) + @($adjectives[$pair[1]])) -join "`t"))
            }
        }
        $frequency = [IO.StreamReader]::new($wordNet.GetEntry('wordnet/cntlist.rev').Open())
        try {
            while ($null -ne ($line = $frequency.ReadLine())) {
                if ($line -match '^([a-z]+)%\S+ \d+ (\d+)$') {
                    $english.WriteLine("@$($Matches[1])`t$($Matches[2])")
                }
            }
        } finally { $frequency.Dispose() }
    } finally { $english.Dispose() }

    $source = [IO.StreamReader]::new($thesaurus.GetEntry('openthesaurus.txt').Open(), $utf8)
    $german = [IO.StreamWriter]::new((Join-Path $output 'de.tsv'), $false, $utf8)
    try {
        $german.WriteLine('# OpenThesaurus, https://www.openthesaurus.de, CC BY-SA 4.0. See OpenThesaurus-LICENSE.txt.')
        $german.WriteLine('# Adapted for OniMD: UTF-8, tab-separated synonym groups, without usage annotations.')
        while ($null -ne ($line = $source.ReadLine())) {
            if ($line.StartsWith('#')) {
                if ($line -match '(Copyright|Automatically generated)') { $german.WriteLine($line) }
                continue
            }
            $words = foreach ($term in $line.Split(';')) {
                $word = ($term -replace '\s*\([^()]*\)' -replace '\s+', ' ').Trim()
                if ($word) { $word }
            }
            if ($words) { $german.WriteLine(($words -join "`t")) }
        }
    } finally {
        $german.Dispose()
        $source.Dispose()
    }
} finally {
    $thesaurus.Dispose()
    $wordNet.Dispose()
}

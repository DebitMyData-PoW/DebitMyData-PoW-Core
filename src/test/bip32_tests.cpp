// Copyright (c) 2013-present The Bitcoin Core developers
// Distributed under the MIT software license, see the accompanying
// file COPYING or http://www.opensource.org/licenses/mit-license.php.

#include <boost/test/unit_test.hpp>

#include <clientversion.h>
#include <key.h>
#include <key_io.h>
#include <streams.h>
#include <test/util/setup_common.h>
#include <util/bip32.h>
#include <util/strencodings.h>

#include <string>
#include <vector>

namespace {

struct TestDerivation {
    std::string pub;
    std::string prv;
    unsigned int nChild;
};

struct TestVector {
    std::string strHexMaster;
    std::vector<TestDerivation> vDerive;

    explicit TestVector(std::string strHexMasterIn) : strHexMaster(strHexMasterIn) {}

    TestVector& operator()(std::string pub, std::string prv, unsigned int nChild) {
        vDerive.emplace_back();
        TestDerivation &der = vDerive.back();
        der.pub = pub;
        der.prv = prv;
        der.nChild = nChild;
        return *this;
    }
};

TestVector test1 =
  TestVector("000102030405060708090a0b0c0d0e0f")
    ("22mf3k3bWFsYN8kx6WWt2WTT32nU76P8AnZhjeEaz8hziF7Mpn6Vsz5fmBY7u3vijwhXZPkspXjiGMErZMSrSkuDrty7Pjnrybb4X96VPFe16QiM",
     "22mcNopc9rN1UJPPoJ2oZQRv2feXNYMHgP6ytH1fPLKb6gmpquJAjSYMWdjoRCf5SRp7VUDyt2nh7hwWFYvfJTfPDGw7Jx68kS4YvNyteDJsQJzd",
     BIP32_HARDENED_FLAG)
    ("22mf3k5rvFaqqE255f81jiDKfupaDRCgXAeBkKr1t6oNqDJZ79No4QKCrJgUJqCHSh1S6PyAPPyFh5sveKqpahvxExra7wRfEWtxjf2cwZGE39o8",
     "22mcNorsZr5JwPeWnSdwGcBnfYgdUsAr2mBTtxd6HJQyDey28GaTurmtbkt9pyvRmqXVTBGsaQ61z6JM8Ggh27FfQ51Bq1xotg2Fp5zXVeTEZNDi",
     1)
    ("22mf3k833TNPicix9Va4BSUDYWZTsUafdAfv3GAgih59e9wMKNvJC87dAGFNYFGk26x9SMgnSBPhoCUR7v9ZQBG88eWQ4EdW5zXy1Hm9irE7tMmc",
     "22mcNou3h3rrpnMPrH5yiLSgY9RX8vYq8mDCBtwm7tgk2bbpLW7y3aaJuiT44PycqSTGVdMdGCucRB1JYQdDFEbTNrAgGXjmcjn2fknqsBLQkgX1",
     BIP32_HARDENED_FLAG | 2)
    ("22mf3kAeKVuDaKboZMjrGh4cusZW1hjY9SDW2bhvPwQSoKoiknmVJvsTbAgvToHvrYpakiCtAnmgQaQz6NUhgtMffhxYtpXUE5V2h1T4rwUswYoJ",
     "22mcNowey6PggVEFG9Fmob35uWRZH9hhf2knBEUzo923BmUBmuyAAPL9Lctbyx1qTQgmz8peeoNZLbR8SdpwzpcNZyG7vtMLAtiGcN4b5oy6FGDD",
     2)
    ("22mf3kCsiLLLXW5UYSDKzPKpzm4fKnYpt4opE3BohCMyGeFHN9s7fze9xNGPPUcvExcjVBX1LvnAMd9tCvu3gyf6sRZ29jK2QufvX28yi63okWzY",
     "22mcNoytMvpodfhvFDjFXHJHzPvibEWzPfM6Nfxt6PyZf5ukPH4nXT6qhpU4udLEusMBRCcnMRHnuWEac71rT22uvAehyHbRGSo6KX34FKXvx4e2",
     1000000000)
    ("22mf3kEbUp1wmdCrjxZ7SVsPj4mfKanQBtJdFqSCFSeMQrKfrrzX4X4QcdNYT7SqBospCfDHtS86AAMaoXKSi5WbiGpBGbrSVi9W9q6bdLH7wpL4",
     "22mcNp1c8QWQsnqJSk52yPqrihdib2kZhUquQUDGeeFwoHz8szCBuyX6N5aDyGC27nGJVp2BcCemrMH7j7BrpZ6veHcMWd6BVZhr2oNcc4c1NByH",
     0);

TestVector test2 =
  TestVector("fffcf9f6f3f0edeae7e4e1dedbd8d5d2cfccc9c6c3c0bdbab7b4b1aeaba8a5a29f9c999693908d8a8784817e7b7875726f6c696663605d5a5754514e4b484542")
    ("22mf3k3bWFsYN8kx6W8PMccXKUzBsLaGbUBxZKpNiRejYDVUh55X5AEShcSHVQ2oiewtXJK7cSQNRkKMp5Eaft6922t7Lbj4SS5ZBTUAVXaDun4W",
     "22mcNopc9rN1UJPPoHeJtWazK7rF8nYS74jEhxbT7dGKvf9wiCHBvch8T4dy1YirVcKfaiGjJn59Zz3YSeTPQW5mutJS5QWCzaQTexEWsaHKQWfs",
     0)
    ("22mf3k6sFXbEKcmnB2PyekPuCYnbPhY1rBASqsz85bTkzHuLem3y3jVnmmGrjyVmcT2txWdbnJdNB9QCnEQ1MmEqSNUmcsmo7LRhZaxH9xkaZGAH",
     "22mcNossu85hRnQDsouuBeNNCBeef9WBMmhizWmCUo5MNjZoftFduBxUXDUYG8E8JFPWR7vy8g5ZJRCxZzy2E4NGxpXbUQgd3xtdQ5eRRwWyGuws",
     0xFFFFFFFF)
    ("22mf3k82JnCFqzfxHCGBqAqtr28Gx6HEkiecXy9CcWrfkwe73DMCWMPD5yLeLat1jCmW4J9XKxUDnScdNu4shY9KZ6dEFQrRAh9xaTLYkoY4ZyVD",
     "22mcNou2xNgixAJPyyn7N4pMqezLDYFQGKBtgbvH1iUG9PJa4LYsMoqtqRYKrjacGyeEu2AJ2T6kwUDTgSCkznjt6Pq32qQrPjQMesRkxi23DLa5",
     1)
    ("22mf3kAqHCDEnAKFUHsryEW3Qz5DBRp7FpqXoHahUMvL6FXTUtB4fetjnsF2iRgCrzeCLtKyso7K25jwCys8iT3kWMxhA18d1uhPnP7Di3yEz3DD",
     "22mcNowqvnhhtKwhB5PnW8UWQcwGSsnGmRNowvMmsZXvUhBvW1NjX7MRYKSiEaNou1MSbL7ejCPqKsm8tkuY9qdQUQJrKyBPCaWL3MEBhBcobPGG",
     0xFFFFFFFE)
    ("22mf3kC1K7BB8miDBaq6ZxyrxMauNLYacspAJKHRMte2W6HijLXPbkZfoPmPp4LLNC1inqmdWbcNj8MG4dWJ78vs25KPcH2wWTzVCFLJHawTRB8J",
     "22mcNoy1xhfeEwLetNM26rxKwzSxdnWk8UMSSx4Vm6FctXxBkTj4TD2MYqy5LD5YHdmpssgwRWDcKG8iUa2dXMaJy69XVo7vWiiMfgpCDFRdhZ82",
     2)
    ("22mf3kDNM4cPeHtXRL6HTh3zeLLHLjc7j895NyT3FJRNzj5aKQijAvCbZaLLp8jQeKb5VMpqjsXt924H47wMby2YvPaFBvCmbQMmvvdVUFdRcgwg",
     "22mcNozNzf6rkTWy87cCzb2TdyCLcBaHEigMXcE7eW2yPAk3LXvQ2NfHK2Y2LHVDHnnuwuzo9nyF8iEZAcaX35tgC98GDbyS1n8VPPBXmKxLXScr",
     0);

TestVector test3 =
  TestVector("4b381541583be4423346c643850da4b320e46a87ae3d2a4e6da11eba819cd4acba45d239319ac14f863b8d5ab5a0d0c64d2e8a1e7d1457df2e5a3c51c73235be")
    ("22mf3k3bWFsYN8kx6VBqX9127gySuDDbhE47q3A9Gpwm6VBZV3KkLpNgfZhX1t2LhUYUAUPsUGQFS8zBfWYDaioBTTDmUixxfAe12FBgC41Cue1V",
     "22mcNopc9rN1UJPPoGhm42yV7KqWAfBmCpbPyfwDg2ZMUvr2WAXRCGqNR1uCY2iafZLtunyQ4LzqftUHA16zijWvLfmwKvnmdmqodExBEEAwLuzE",
      BIP32_HARDENED_FLAG)
    ("22mf3k5xhzqNVp8KSgivvN9MckECZuaD5NuXjSePDeBSwRVUrJLsoPsTXeAJjBkBDCu4ufmNK3N1AywPA919vf37e2U3RQ4uYiVVpjN36iQT3ayZ",
     "22mcNoryMbKqbykm9UErTG7pcP6FqMYNaySot5RTcqo3Ks9wsRYYerL9H6MzFLUw1uJDqF83UMwdYYCuceedsJjW6RY8xMvggX15SMy8tBbasAMA",
      0);

TestVector test4 =
  TestVector("3ddd5602285899a946114506157c7997e5444528f3003f6134712147db19b678")
    ("22mf3k3bWFsYN8kx6XFM5yjNvViunqTBs9JXaHHqgCgSgMiQAtDZg2HHRmv57a9bNVz4E3w12R5Ud5kxQKQzi91CNY5dPVPFjiwxq9nMR8s8VLCW",
     "22mcNopc9rN1UJPPoJmGcshqv8ay4HRMNjqoiv4v5QJ34oNsC1REXUjyBE7kdisrna5J6NSMgTBiopoUve7d1PcBFkbbiS2dfpihHX63NzM9Uz6D",
     BIP32_HARDENED_FLAG)
    ("22mf3k6kceFf2WX4YA8NDc4JhW81ZHP58rc482bTLYecf1AU9Nkcnaci9uxkTjjs8XcRMU2mPN7sEggterLgmqnemdPgRXhghbm4DCauTwF7aGG3",
     "22mcNosmGEk88g9WEweHkW2mh8z4pjMEeT9LGfNXjkGD3SpwAVxHe35PuNARytRn2ctUTLRP7yku39Fb1amp6zyqtmEUeHQwM2e9HWM5BjC29qSe",
     BIP32_HARDENED_FLAG | 1)
    ("22mf3k8tJJF432F78qHDrkLDbbzbQTKFDMXkvgXWAKQ8rfMZb9qwJT7Bs95iLdgdfNo433pNkFtoM99Edpq1gJPTvLgcnsVXkZVYA51GMzqCr1x5",
     "22mcNoutwtjX9BsYqco9PeJgbErefuHQix535KJaZX1jF722cH3c9uZscbHPrnPk7gHWHRBnEAMizutgtHjdpPuo23cwsXkeN8gPcN2cspoK7Nrc",
     0);

const std::vector<std::string> TEST5 = {
    "22mf3k3bWFsYN8kx6VAnV1V6qB7vW8JWbYxW8EWAegp3fm3oEezEQjSLAngygbEmKgZsK8Ahu8Sg7YAC5VBAk3saRU8e9qTwHKFnxGKXTgp3uajT",
    "22mcNopc9rN1UJPPoGgi1uTZpoyymaGg79VnGsHF3tRe4CiGFnBuGBu1vEtfCkB2uueqMH1wwjP4dLieXPcR9gRvvRrNBkFcrEk3w9nB7vT5X4KE",
    "22mf3k3bWFsYN8kx6VAnV1V6qB7vW8JWbYxW8EWAegp3fm3oEezEQjSLAngygbNYJPVfSXsQofizwAUg5JTZqiL3J4x1ez2DiHrYYEwZ1fJUq63Z",
    "22mcNopc9rN1UJPPoGgi1uTZpoyymaGg79VnGsHF3tRe4CiGFnBuGBu1vEtfCkBQ2JKWr88xomGt1Vivch223pfYkK6RVU1uLSXjVK5fmuJfcL1Z",
    "22mf3k3bWFsYN8kx6VAnV1V6qB7vW8JWbYxW8EWAegp3fm3oEezEQjSLAngygbGi4roKLybP8GGFpSjp5SVmWxzC97qV2d71PZQUrFyXrBX2oJYo",
    "22mcNopc9rN1UJPPoGgi1uTZpoyymaGg79VnGsHF3tRe4CiGFnBuGBu1vEtfCk5ZnmdAkZrw8Mp8tmz4cq4Dj5KhbMyts76h1i5foL7ecRRyD2BF",
    "22mcNopcag6VZhUr6LtowZipszRQ18hYbtnWRMZJ8aogMLBtDyX2gKDLahLnGAc8rhF3mM2ERXfqCBW1Eri5cx1cQo5wumUMtW2sAFEKwhC49Sn5",
    "22mf3k3bw5c2TXrQPZNtQfkMtMZLjgjP6JFEGinDjPC5xtXRCrKMprkeqF96k1vh16gJzKLNTwWTZKZxbz2RcMtx1GWrGiGgD8AkEzQk5SuL1zBZ",
    "22mcNopc9rN1UNBQx8LhH3i7L5mfP18HfgMCqFyuZerksi4K9yLiNX8DApahSUEdMNfPCELSVJQAJt3CZ2QtUutQcYtXD7KCRZr3aNGtPPWZneiW",
    "22mf3k3bWFsYNCYyFLpmk9jeLSuc7ZA8A5ovgdCqATFAVGPr8r93X4fXRNP1vKZBVn6eRCeaXiEng279v9jEUKmkD2KRa47WkByvf7TJX9DiMv5J",
    "DMwo58pR1QLEFihHiXPVykYB6fJmsTeHvyTp7hRThAtCX8CvYzgPcn8XnmdfHGMQzT7ayAmfo4z3gY5KfbrZWZ6St24UVf2Qgo6oujFktLHdHY4",
    "DMwo58pR1QLEFihHiXPVykYB6fJmsTeHvyTp7hRThAtCX8CvYzgPcn8XnmdfHPmHJiEDXkTiJTVV9rHEBUem2mwVbbNfvT2MTcAqj3nesx8uBf9",
    "22mcNopc9rN1UJPPoGgi1uTZpoyymaGg79VnGsHF3tRe4CiGFnBuGBu1vEtfCk3d3bPiiiSFuDzZBsQScsjcxAD5siH3zKTcuTvyuLTeDuQ42n5s",
    "22mcNopc9rN1UJPPoGgi1uTZpoyymaGg79VnGsHF3tRe4CiGFnBuGBu1vEtfCk5ZnmdAkZrw8Mp8tmz4cq4DeYTLgpxe5ePS2TDxUdpdEdeD95iv",
    "22mf3k3bWFsYN8kx6VAnV1V6qB7vW8JWbYxW8EWAegp3fm3oEezEQjSLAngygbJep32mNq24MQ5qXMKS5PpNHt6ormYKuQk5VoZAkFdYEfUxYFyX",
    "xprv9s21ZrQH143K3QTDL4LXw2F7HEK3wJUD2nW2nRk4stbPy6cq3jPPqjiChkVvvNKmPGJxWUtg6LnF5kejMRNNU3TGtRBeJgk33yuGBxrMPHL"
};

void RunTest(const TestVector& test)
{
    std::vector<std::byte> seed{ParseHex<std::byte>(test.strHexMaster)};
    CExtKey key;
    CExtPubKey pubkey;
    key.SetSeed(seed);
    pubkey = key.Neuter();
    for (const TestDerivation &derive : test.vDerive) {
        unsigned char data[74];
        key.Encode(data);
        pubkey.Encode(data);

        // Test private key
        BOOST_CHECK(EncodeExtKey(key) == derive.prv);
        BOOST_CHECK(DecodeExtKey(derive.prv) == key); //ensure a base58 decoded key also matches

        // Test public key
        BOOST_CHECK(EncodeExtPubKey(pubkey) == derive.pub);
        BOOST_CHECK(DecodeExtPubKey(derive.pub) == pubkey); //ensure a base58 decoded pubkey also matches

        // Derive new keys
        CExtKey keyNew;
        BOOST_CHECK(key.Derive(keyNew, derive.nChild));
        CExtPubKey pubkeyNew = keyNew.Neuter();
        if (!(derive.nChild & BIP32_HARDENED_FLAG)) {
            // Compare with public derivation
            CExtPubKey pubkeyNew2;
            BOOST_CHECK(pubkey.Derive(pubkeyNew2, derive.nChild));
            BOOST_CHECK(pubkeyNew == pubkeyNew2);
        }
        key = keyNew;
        pubkey = pubkeyNew;
    }
}

}  // namespace

BOOST_FIXTURE_TEST_SUITE(bip32_tests, BasicTestingSetup)

BOOST_AUTO_TEST_CASE(bip32_test1) {
    RunTest(test1);
}

BOOST_AUTO_TEST_CASE(bip32_test2) {
    RunTest(test2);
}

BOOST_AUTO_TEST_CASE(bip32_test3) {
    RunTest(test3);
}

BOOST_AUTO_TEST_CASE(bip32_test4) {
    RunTest(test4);
}

BOOST_AUTO_TEST_CASE(bip32_test5) {
    for (const auto& str : TEST5) {
        auto dec_extkey = DecodeExtKey(str);
        auto dec_extpubkey = DecodeExtPubKey(str);
        BOOST_CHECK_MESSAGE(!dec_extkey.key.IsValid(), "Decoding '" + str + "' as xprv should fail");
        BOOST_CHECK_MESSAGE(!dec_extpubkey.pubkey.IsValid(), "Decoding '" + str + "' as xpub should fail");
    }
}

BOOST_AUTO_TEST_CASE(bip32_derive_ext_key)
{
    const CExtKey master{DecodeExtKey(test1.vDerive[0].prv)};
    const std::vector<uint32_t> path{test1.vDerive[0].nChild, test1.vDerive[1].nChild};
    const auto derived{DeriveExtKey(master, path)};
    BOOST_REQUIRE(derived);
    BOOST_CHECK(EncodeExtKey(derived->first) == test1.vDerive[2].prv);

    KeyOriginInfo expected_origin;
    expected_origin.fingerprint = master.id_key_fingerprint();
    expected_origin.path = path;
    BOOST_CHECK(derived->second == expected_origin);

    const auto root{DeriveExtKey(master, {})};
    BOOST_REQUIRE(root);
    BOOST_CHECK(root->first == master);
    expected_origin.path.clear();
    BOOST_CHECK(root->second == expected_origin);

    CExtKey max_depth{master};
    for (auto i{0}; i++ < 255;) {
        CExtKey next_key;
        BOOST_REQUIRE(max_depth.Derive(next_key, 0));
        max_depth = next_key;
    }
    BOOST_CHECK(!DeriveExtKey(max_depth, {0}));
}

BOOST_AUTO_TEST_CASE(bip32_has_hardened_derivation)
{
    const std::vector<uint32_t> empty;
    const std::vector<uint32_t> unhardened{0, 1, 2};
    const std::vector<uint32_t> hardened{BIP32_HARDENED_FLAG};
    const std::vector<uint32_t> mixed{0, BIP32_HARDENED_FLAG | 1, 2};
    BOOST_CHECK(!HasHardenedDerivation(empty));
    BOOST_CHECK(!HasHardenedDerivation(unhardened));
    BOOST_CHECK(HasHardenedDerivation(hardened));
    BOOST_CHECK(HasHardenedDerivation(mixed));
}

BOOST_AUTO_TEST_CASE(bip32_max_depth) {
    CExtKey key_parent{DecodeExtKey(test1.vDerive[0].prv)}, key_child;
    CExtPubKey pubkey_parent{DecodeExtPubKey(test1.vDerive[0].pub)}, pubkey_child;

    // We can derive up to the 255th depth..
    for (auto i = 0; i++ < 255;) {
        BOOST_CHECK(key_parent.Derive(key_child, 0));
        std::swap(key_parent, key_child);
        BOOST_CHECK(pubkey_parent.Derive(pubkey_child, 0));
        std::swap(pubkey_parent, pubkey_child);
    }

    // But trying to derive a non-existent 256th depth will fail!
    BOOST_CHECK(key_parent.nDepth == 255);
    BOOST_CHECK(pubkey_parent.nDepth == 255);
    BOOST_CHECK(!key_parent.Derive(key_child, 0));
    BOOST_CHECK(!pubkey_parent.Derive(pubkey_child, 0));
}

BOOST_AUTO_TEST_CASE(parse_hd_keypath)
{
    std::vector<uint32_t> keypath;

    BOOST_CHECK(ParseHDKeypath("1/1/1/1/1/1/1/1/1/1/1/1/1/1/1/1/1/1/1/1/1/1/1/1/1/1/1/1", keypath));
    BOOST_CHECK(!ParseHDKeypath("///////////////////////////", keypath));

    BOOST_CHECK(ParseHDKeypath("1/1/1/1/1/1/1/1/1/1/1/1/1/1/1/1/1/1/1/1/1/1/1/1/1/1/1'/1", keypath));
    BOOST_CHECK(!ParseHDKeypath("//////////////////////////'/", keypath));

    BOOST_CHECK(ParseHDKeypath("1/1/1/1/1/1/1/1/1/1/1/1/1/1/1/1/1/1/1/1/1/1/1/1/1/1/1/", keypath));
    BOOST_CHECK(!ParseHDKeypath("1///////////////////////////", keypath));

    BOOST_CHECK(ParseHDKeypath("1/1/1/1/1/1/1/1/1/1/1/1/1/1/1/1/1/1/1/1/1/1/1/1/1/1/1'/", keypath));
    BOOST_CHECK(!ParseHDKeypath("1/'//////////////////////////", keypath));

    BOOST_CHECK(ParseHDKeypath("", keypath));
    BOOST_CHECK(!ParseHDKeypath(" ", keypath));

    BOOST_CHECK(ParseHDKeypath("0", keypath));
    BOOST_CHECK(!ParseHDKeypath("O", keypath));

    BOOST_CHECK(ParseHDKeypath("0000'/0000'/0000'", keypath));
    BOOST_CHECK(!ParseHDKeypath("0000,/0000,/0000,", keypath));

    BOOST_CHECK(ParseHDKeypath("01234", keypath));
    BOOST_CHECK(!ParseHDKeypath("0x1234", keypath));

    BOOST_CHECK(ParseHDKeypath("1", keypath));
    BOOST_CHECK(!ParseHDKeypath(" 1", keypath));

    BOOST_CHECK(ParseHDKeypath("42", keypath));
    BOOST_CHECK(!ParseHDKeypath("m42", keypath));

    // A path element's numeric part is capped at 2^31-1; the top bit is
    // reserved for the hardened marker (h or ').
    BOOST_CHECK(ParseHDKeypath("2147483647", keypath));  // 0x7fffffff, largest normal index
    BOOST_CHECK(!ParseHDKeypath("2147483648", keypath)); // 0x80000000, would set the hardened bit
    BOOST_CHECK(!ParseHDKeypath("4294967295", keypath)); // 0xffffffff
    BOOST_CHECK(!ParseHDKeypath("4294967296", keypath)); // uint32_t max + 1

    BOOST_CHECK(ParseHDKeypath("m", keypath));
    BOOST_CHECK(!ParseHDKeypath("n", keypath));

    BOOST_CHECK(ParseHDKeypath("m/", keypath));
    BOOST_CHECK(!ParseHDKeypath("n/", keypath));

    BOOST_CHECK(ParseHDKeypath("m/0", keypath));
    BOOST_CHECK(!ParseHDKeypath("n/0", keypath));

    BOOST_CHECK(ParseHDKeypath("m/0'", keypath));
    BOOST_CHECK(!ParseHDKeypath("m/0''", keypath));

    BOOST_CHECK(ParseHDKeypath("m/0h", keypath));
    BOOST_CHECK(!ParseHDKeypath("m/0hh", keypath));
    BOOST_CHECK(!ParseHDKeypath("m/0x", keypath));
    BOOST_CHECK(!ParseHDKeypath("m/0a", keypath));
    BOOST_CHECK(!ParseHDKeypath("m/0G", keypath));
    BOOST_CHECK(!ParseHDKeypath("m/h0", keypath));

    keypath.clear();
    BOOST_REQUIRE(ParseHDKeypath("m/0h/1h/2h", keypath));
    BOOST_REQUIRE_EQUAL(keypath.size(), 3);
    BOOST_CHECK_EQUAL(keypath[0], BIP32_HARDENED_FLAG);
    BOOST_CHECK_EQUAL(keypath[1], BIP32_HARDENED_FLAG | 1);
    BOOST_CHECK_EQUAL(keypath[2], BIP32_HARDENED_FLAG | 2);

    BOOST_CHECK(ParseHDKeypath("m/0'/0'", keypath));
    BOOST_CHECK(ParseHDKeypath("m/0h/0h", keypath));
    BOOST_CHECK(ParseHDKeypath("m/0'/0h", keypath));
    BOOST_CHECK(!ParseHDKeypath("m/'0/0'", keypath));
    BOOST_CHECK(!ParseHDKeypath("m/h0/0'", keypath));

    BOOST_CHECK(ParseHDKeypath("m/0/0", keypath));
    BOOST_CHECK(!ParseHDKeypath("n/0/0", keypath));

    BOOST_CHECK(ParseHDKeypath("m/0/0/00", keypath));
    BOOST_CHECK(!ParseHDKeypath("m/0/0/f00", keypath));

    BOOST_CHECK(ParseHDKeypath("m/0/0/000000000000000000000000000000000000000000000000000000000000000000000000000000000000", keypath));
    BOOST_CHECK(!ParseHDKeypath("m/1/1/111111111111111111111111111111111111111111111111111111111111111111111111111111111111", keypath));

    BOOST_CHECK(ParseHDKeypath("m/0/00/0", keypath));
    BOOST_CHECK(!ParseHDKeypath("m/0'/00/'0", keypath));

    BOOST_CHECK(ParseHDKeypath("m/1/", keypath));
    BOOST_CHECK(!ParseHDKeypath("m/1//", keypath));

    // The cap applies to every element, wherever it sits in the path.
    BOOST_CHECK(ParseHDKeypath("m/2147483647", keypath));
    BOOST_CHECK(!ParseHDKeypath("m/2147483648", keypath));
    BOOST_CHECK(!ParseHDKeypath("m/4294967295", keypath));
    BOOST_CHECK(!ParseHDKeypath("m/4294967296", keypath));

    BOOST_CHECK(ParseHDKeypath("m/0/2147483647", keypath));
    BOOST_CHECK(!ParseHDKeypath("m/0/2147483648", keypath));
    BOOST_CHECK(!ParseHDKeypath("m/0/4294967295", keypath));
    BOOST_CHECK(!ParseHDKeypath("m/0/4294967296", keypath));
}

BOOST_AUTO_TEST_SUITE_END()
